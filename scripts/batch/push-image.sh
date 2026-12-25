#!/bin/bash
# Build an ARM image for the current commit, which must be on GitHub, and push it to ECR.
#
# The C++ code is built for Graviton3 (m7g, c7g, r7g) and later, rather than for the CPU
# of this machine.
set -euo pipefail
export AWS_PAGER="" AWS_REGION=${AWS_REGION:-us-west-2}
cd "$(dirname "$0")/../.."
SHA=$(git rev-parse --short HEAD)
[ -n "$(git branch -r --contains HEAD)" ] || { echo "push $SHA to GitHub first" >&2; exit 1; }
REGISTRY=$(aws sts get-caller-identity --query Account --output text).dkr.ecr.$AWS_REGION.amazonaws.com
IMAGE=$REGISTRY/boggle:$SHA

docker buildx build --platform linux/arm64 --load -t "$IMAGE" \
  --build-arg GIT_SHA="$SHA" \
  --build-arg BUILD_FLAGS="-march=armv8.4-a -mtune=neoverse-v1" - < Dockerfile
aws ecr get-login-password | docker login --username AWS --password-stdin "$REGISTRY"
docker push "$IMAGE"
