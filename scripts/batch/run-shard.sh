#!/bin/bash
# Run one child of a Batch array job. submit.py sets this as the job's command.
#
#   run-shard.sh CLOUD_PATH NUM_SHARDS BREAK_ALL_ARGS...
#
# Each shard has its own directory of results. If Batch retries a shard after losing its
# spot instance, it picks up from the last upload.
set -euo pipefail
CLOUD_PATH=$1
NUM_SHARDS=$2
shift 2
SHARD=${AWS_BATCH_JOB_ARRAY_INDEX:-0}
cd "$(dirname "$0")/../.."
. venv/bin/activate
exec python -u -m boggle.break_all "$@" \
  --cloud_path "$CLOUD_PATH/$SHARD" --shard "$SHARD/$NUM_SHARDS"
