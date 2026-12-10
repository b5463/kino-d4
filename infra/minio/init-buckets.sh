#!/bin/sh
# One-shot bucket and account setup for the production stack (createbucket).
# Runs on every `up`. Each step converges, so a re-run changes nothing.
#
# Three identities, and only this container and the MinIO server hold the first:
#
#   MINIO_ROOT_USER       the MinIO root. Creates buckets, users and policies.
#                         Backup and restore borrow it through this container.
#   S3_ACCESS_KEY         the API. Policy kino-api: read, write and delete in the
#                         media bucket, multipart included; read and list in the
#                         firmware bucket. No admin API, no other bucket.
#   WORKER_S3_ACCESS_KEY  the worker. Policy kino-worker: the media bucket only,
#                         and PutObject under an `original/` prefix is denied.
#                         That turns the worker's "never write an original" rule
#                         from client middleware (apps/worker/src/storage/
#                         derived.ts) into a server refusal. It still deletes
#                         originals: purging a trashed capture is its job
#                         (apps/worker/src/storage/eraser.ts).
#
# The action lists follow the S3 commands the two processes send:
#
#   HeadBucket, ListObjectsV2                      s3:ListBucket
#   GetObject, HeadObject, presigned GET           s3:GetObject
#   PutObject, CreateMultipartUpload, UploadPart,
#   CompleteMultipartUpload                        s3:PutObject
#   DeleteObject, DeleteObjects                    s3:DeleteObject
#   AbortMultipartUpload                           s3:AbortMultipartUpload
#   ListParts                                      s3:ListMultipartUploadParts
#
# Publishing firmware (infra/scripts/publish-firmware.ts) writes the firmware
# bucket, which the API key cannot. Run it with the root key.
set -eu

endpoint="${MINIO_ENDPOINT:-http://object-storage:9000}"

fail() {
  echo "createbucket: $*" >&2
  exit 1
}

for name in MINIO_ROOT_USER MINIO_ROOT_PASSWORD S3_ACCESS_KEY S3_SECRET_KEY \
  WORKER_S3_ACCESS_KEY WORKER_S3_SECRET_KEY S3_BUCKET S3_FIRMWARE_BUCKET; do
  eval "value=\${$name:-}"
  [ -n "$value" ] || fail "$name is not set"
done
[ "$S3_ACCESS_KEY" != "$MINIO_ROOT_USER" ] ||
  fail "S3_ACCESS_KEY must differ from MINIO_ROOT_USER: the API must not hold the root key"
[ "$WORKER_S3_ACCESS_KEY" != "$MINIO_ROOT_USER" ] ||
  fail "WORKER_S3_ACCESS_KEY must differ from MINIO_ROOT_USER: the worker must not hold the root key"
[ "$WORKER_S3_ACCESS_KEY" != "$S3_ACCESS_KEY" ] ||
  fail "WORKER_S3_ACCESS_KEY must differ from S3_ACCESS_KEY: one MinIO user carries one policy"
# MinIO's own limits, checked here so the message names the variable.
[ "${#S3_ACCESS_KEY}" -ge 3 ] || fail "S3_ACCESS_KEY needs 3 characters or more"
[ "${#WORKER_S3_ACCESS_KEY}" -ge 3 ] || fail "WORKER_S3_ACCESS_KEY needs 3 characters or more"
[ "${#S3_SECRET_KEY}" -ge 8 ] || fail "S3_SECRET_KEY needs 8 characters or more"
[ "${#WORKER_S3_SECRET_KEY}" -ge 8 ] || fail "WORKER_S3_SECRET_KEY needs 8 characters or more"

mc alias set local "$endpoint" "$MINIO_ROOT_USER" "$MINIO_ROOT_PASSWORD" >/dev/null
mc mb --ignore-existing "local/$S3_BUCKET"
mc mb --ignore-existing "local/$S3_FIRMWARE_BUCKET"

cat > /tmp/kino-api.json <<JSON
{
  "Version": "2012-10-17",
  "Statement": [
    {
      "Effect": "Allow",
      "Action": ["s3:GetBucketLocation", "s3:ListBucket", "s3:ListBucketMultipartUploads"],
      "Resource": ["arn:aws:s3:::$S3_BUCKET", "arn:aws:s3:::$S3_FIRMWARE_BUCKET"]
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
      "Effect": "Allow",
      "Action": ["s3:GetObject"],
      "Resource": ["arn:aws:s3:::$S3_FIRMWARE_BUCKET/*"]
    }
  ]
}
JSON

cat > /tmp/kino-worker.json <<JSON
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
      "Resource": ["arn:aws:s3:::$S3_BUCKET/*/original/*"]
    }
  ]
}
JSON

# One user, exactly one policy. `policy create` replaces the document and
# `user add` on an existing user resets its secret, so a changed value in the
# environment file takes effect on the next run. `attach` fails when the policy
# is already attached, so the attachment is read back instead of trusting the
# exit code, and anything else found on the user is detached.
account() {
  policy="$1"
  access_key="$2"
  secret_key="$3"

  mc admin policy create local "$policy" "/tmp/$policy.json" >/dev/null
  mc admin user add local "$access_key" "$secret_key" >/dev/null
  mc admin policy attach local "$policy" --user "$access_key" >/dev/null 2>&1 || true

  attached="$(mc admin user info local "$access_key" --json |
    tr -d ' \n' | sed -n 's/.*"policyName":"\([^"]*\)".*/\1/p')"
  for other in $(printf '%s' "$attached" | tr ',' ' '); do
    [ "$other" = "$policy" ] ||
      mc admin policy detach local "$other" --user "$access_key" >/dev/null
  done
  attached="$(mc admin user info local "$access_key" --json |
    tr -d ' \n' | sed -n 's/.*"policyName":"\([^"]*\)".*/\1/p')"
  [ "$attached" = "$policy" ] ||
    fail "the $policy account carries policy '$attached', expected '$policy'"
  echo "createbucket: account for policy $policy is in place"
}

account kino-api "$S3_ACCESS_KEY" "$S3_SECRET_KEY"
account kino-worker "$WORKER_S3_ACCESS_KEY" "$WORKER_S3_SECRET_KEY"
