#!/bin/bash
# One-time AWS setup for breaking boards on Batch. Run this with admin credentials.
#
#   scripts/batch/admin-setup.sh BUCKET IAM_USER
#
# This creates an S3 bucket for results, an ECR repository for the image, a role that
# lets jobs write to the bucket, and a policy that lets IAM_USER use all three and run
# boggle-break jobs on any existing Batch queue. It's safe to run again, which updates
# the permissions.
set -euo pipefail
[ $# = 2 ] || { sed -n '2,9s/^# \{0,1\}//p' "$0" >&2; exit 2; }
BUCKET=$1
OPERATOR=$2
export AWS_PAGER="" AWS_REGION=${AWS_REGION:-us-west-2}
ACCOUNT=$(aws sts get-caller-identity --query Account --output text)

if aws s3api head-bucket --bucket "$BUCKET" 2> /dev/null; then
  echo "s3://$BUCKET already exists"
else
  aws s3api create-bucket --bucket "$BUCKET" --region "$AWS_REGION" \
    --create-bucket-configuration "LocationConstraint=$AWS_REGION" > /dev/null
  echo "created s3://$BUCKET"
fi

if aws ecr describe-repositories --repository-names boggle > /dev/null 2>&1; then
  echo "ECR repository boggle already exists"
else
  aws ecr create-repository --repository-name boggle > /dev/null
  echo "created ECR repository boggle"
fi

BUCKET_ACCESS=$(cat <<JSON
  {"Effect": "Allow", "Action": ["s3:ListBucket", "s3:GetBucketLocation"],
   "Resource": "arn:aws:s3:::$BUCKET"},
  {"Effect": "Allow",
   "Action": ["s3:GetObject", "s3:PutObject", "s3:DeleteObject", "s3:AbortMultipartUpload"],
   "Resource": "arn:aws:s3:::$BUCKET/*"}
JSON
)

if aws iam get-role --role-name boggle-batch-job > /dev/null 2>&1; then
  echo "role boggle-batch-job already exists"
else
  aws iam create-role --role-name boggle-batch-job --assume-role-policy-document \
    '{"Version": "2012-10-17", "Statement": [{"Effect": "Allow", "Principal": {"Service": "ecs-tasks.amazonaws.com"}, "Action": "sts:AssumeRole"}]}' > /dev/null
  echo "created role boggle-batch-job"
fi
aws iam put-role-policy --role-name boggle-batch-job --policy-name results \
  --policy-document "{\"Version\": \"2012-10-17\", \"Statement\": [$BUCKET_ACCESS]}"

DOCUMENT=$(cat <<JSON
{"Version": "2012-10-17", "Statement": [
$BUCKET_ACCESS,
  {"Effect": "Allow",
   "Action": ["ecr:BatchCheckLayerAvailability", "ecr:InitiateLayerUpload",
              "ecr:UploadLayerPart", "ecr:CompleteLayerUpload", "ecr:PutImage",
              "ecr:BatchGetImage", "ecr:GetDownloadUrlForLayer",
              "ecr:DescribeRepositories", "ecr:DescribeImages", "ecr:ListImages"],
   "Resource": "arn:aws:ecr:$AWS_REGION:$ACCOUNT:repository/boggle"},
  {"Effect": "Allow", "Action": "ecr:GetAuthorizationToken", "Resource": "*"},
  {"Effect": "Allow", "Action": "iam:PassRole",
   "Resource": "arn:aws:iam::$ACCOUNT:role/boggle-batch-job",
   "Condition": {"StringEquals": {"iam:PassedToService": "ecs-tasks.amazonaws.com"}}},
  {"Effect": "Allow", "Action": ["batch:RegisterJobDefinition", "batch:SubmitJob"],
   "Resource": ["arn:aws:batch:$AWS_REGION:$ACCOUNT:job-definition/boggle-break",
                "arn:aws:batch:$AWS_REGION:$ACCOUNT:job-definition/boggle-break:*",
                "arn:aws:batch:$AWS_REGION:$ACCOUNT:job-queue/*"]},
  {"Effect": "Allow", "Action": ["batch:DescribeJobs", "batch:ListJobs"], "Resource": "*"},
  {"Effect": "Allow", "Action": "logs:GetLogEvents",
   "Resource": "arn:aws:logs:$AWS_REGION:$ACCOUNT:log-group:/aws/batch/job:*"}
]}
JSON
)
POLICY=arn:aws:iam::$ACCOUNT:policy/boggle-batch-operator
if aws iam get-policy --policy-arn "$POLICY" > /dev/null 2>&1; then
  aws iam create-policy-version --policy-arn "$POLICY" --set-as-default \
    --policy-document "$DOCUMENT" > /dev/null
  echo "updated policy boggle-batch-operator"
else
  aws iam create-policy --policy-name boggle-batch-operator \
    --policy-document "$DOCUMENT" > /dev/null
  echo "created policy boggle-batch-operator"
fi
aws iam attach-user-policy --user-name "$OPERATOR" --policy-arn "$POLICY"
echo "attached it to $OPERATOR"
