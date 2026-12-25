#!/usr/bin/env python
"""Break board classes on AWS Batch, using an array job with one shard per child.

Arguments after -- go to boggle.break_all, for example:

    scripts/batch/submit.py --run test-1 --shards 29 --image $(git rev-parse --short HEAD) \\
        --results s3://my-bucket/runs --queue my-queue -- \\
        'aeijou bcdfgmpqvwxz hklnrsty, corner:abcdefghijklmnopqrstuvwxyz' 3500 \\
        --size 44 --switchover_score 6000 --board_ids 27818,162398

Results go to RESULTS/RUN/SHARD/*.ndjson. Submitting the same command again only breaks the
classes that are missing from there.
"""

import argparse
import json
import re

import boto3

JOB_NAME = "boggle-break"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--run", required=True, help="Name for this run")
    parser.add_argument("--shards", type=int, required=True, help="2 to 10,000")
    parser.add_argument("--image", required=True, help="Tag of the image in ECR")
    parser.add_argument("--results", required=True, help="s3://bucket/path for results")
    parser.add_argument("--queue", required=True, help="Batch job queue")
    parser.add_argument("--region", default="us-west-2")
    parser.add_argument("--vcpus", type=int, default=1)
    parser.add_argument(
        "--memory",
        type=int,
        default=7500,
        help="Hard limit for each shard, in MiB. The default fits four shards on a 32 GB "
        "machine, but 8192 would only fit three.",
    )
    parser.add_argument(
        "--timeout_hours", type=float, default=12, help="Limit for each attempt"
    )
    parser.add_argument(
        "--dry_run", action="store_true", help="Print the job without submitting it"
    )
    parser.add_argument("break_all_args", nargs="+")
    args = parser.parse_args()
    if not 2 <= args.shards <= 10_000:
        parser.error("Batch array jobs have 2 to 10,000 children")
    if not re.fullmatch(r"[\w-]+", args.run):
        parser.error("--run can only have letters, digits, hyphens and underscores")

    account = boto3.client("sts").get_caller_identity()["Account"]
    registry = f"{account}.dkr.ecr.{args.region}.amazonaws.com"
    job_definition = {
        "jobDefinitionName": JOB_NAME,
        "type": "container",
        "platformCapabilities": ["EC2"],
        "containerProperties": {
            "image": f"{registry}/boggle:{args.image}",
            "command": [
                "/usr/local/app/hybrid-boggle/scripts/batch/run-shard.sh",
                f"{args.results.rstrip('/')}/{args.run}",
                str(args.shards),
                *args.break_all_args,
            ],
            "jobRoleArn": f"arn:aws:iam::{account}:role/boggle-batch-job",
            "resourceRequirements": [
                {"type": "VCPU", "value": str(args.vcpus)},
                {"type": "MEMORY", "value": str(args.memory)},
            ],
        },
        # Retry when a spot instance is reclaimed. Other failures, such as running out of
        # memory, would only happen again.
        "retryStrategy": {
            "attempts": 10,
            "evaluateOnExit": [
                {"onStatusReason": "Host EC2*", "action": "RETRY"},
                {"onReason": "*", "action": "EXIT"},
            ],
        },
        "timeout": {"attemptDurationSeconds": int(args.timeout_hours * 3600)},
    }
    print(json.dumps(job_definition, indent=2))
    if args.dry_run:
        return

    batch = boto3.client("batch", region_name=args.region)
    definition = batch.register_job_definition(**job_definition)
    job = batch.submit_job(
        jobName=f"{JOB_NAME}-{args.run}",
        jobQueue=args.queue,
        jobDefinition=definition["jobDefinitionArn"],
        arrayProperties={"size": args.shards},
    )
    print(f"Submitted {job['jobName']}: {job['jobId']}")


if __name__ == "__main__":
    main()
