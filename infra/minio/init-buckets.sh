#!/bin/sh
# One-shot bucket and account setup for the production stack (createbucket).
# Safe to run on every `up`: each step converges.
#
# The worker account is optional. With WORKER_S3_ACCESS_KEY and
# WORKER_S3_SECRET_KEY set, the worker gets its own MinIO user that may read,
# write and delete in the media bucket but may NOT write under an `original/`
# prefix. That turns the worker's "never write an original" rule from client
# middleware (apps/worker/src/storage/derived.ts) into a server refusal. It
# still deletes originals: purging a trashed capture is its job.
#
# Without them the worker keeps using S3_ACCESS_KEY, as before.
set -eu

mc alias set local http://object-storage:9000 "$S3_ACCESS_KEY" "$S3_SECRET_KEY"
mc mb --ignore-existing "local/$S3_BUCKET"
mc mb --ignore-existing "local/$S3_FIRMWARE_BUCKET"

if [ -z "${WORKER_S3_ACCESS_KEY:-}" ] && [ -z "${WORKER_S3_SECRET_KEY:-}" ]; then
  exit 0
fi
if [ -z "${WORKER_S3_ACCESS_KEY:-}" ] || [ -z "${WORKER_S3_SECRET_KEY:-}" ]; then
  echo "set both WORKER_S3_ACCESS_KEY and WORKER_S3_SECRET_KEY, or neither" >&2
  exit 1
fi
if [ "$WORKER_S3_ACCESS_KEY" = "$S3_ACCESS_KEY" ]; then
  echo "WORKER_S3_ACCESS_KEY must differ from S3_ACCESS_KEY (that one is the MinIO root user)" >&2
  exit 1
fi

policy=/tmp/kino-worker-policy.json
cat > "$policy" <<JSON
{
  "Version": "2012-10-17",
  "Statement": [
    {
      "Effect": "Allow",
      "Action": ["s3:GetBucketLocation", "s3:ListBucket", "s3:ListBucketMultipartUploads"],
      "Resource": ["arn:aws:s3:::$S3_BUCKET"]
    },
    {
      "Effect": "Allow",
      "Action": [
        "s3:GetObject",
        "s3:PutObject",
        "s3:DeleteObject",
        "s3:AbortMultipartUpload",
        "s3:ListMultipartUploadParts"
      ],
      "Resource": ["arn:aws:s3:::$S3_BUCKET/*"]
    },
    {
      "Effect": "Deny",
      "Action": ["s3:PutObject"],
      "Resource": ["arn:aws:s3:::$S3_BUCKET/rolls/*/captures/*/original/*"]
    }
  ]
}
JSON

# `user add` on an existing user resets its secret; `policy create` replaces.
mc admin user add local "$WORKER_S3_ACCESS_KEY" "$WORKER_S3_SECRET_KEY"
mc admin policy create local kino-worker "$policy"
# `attach` fails when the policy is already attached, so check the result
# rather than the exit code.
mc admin policy attach local kino-worker --user "$WORKER_S3_ACCESS_KEY" >/dev/null 2>&1 || true
mc admin user info local "$WORKER_S3_ACCESS_KEY" | grep -q 'kino-worker'
