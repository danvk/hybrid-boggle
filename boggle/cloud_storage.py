"""Copy files to and from Google Cloud Storage (gs://) and S3 (s3://)."""

import os
from urllib.parse import urlparse


def parse_cloud_path(path: str) -> tuple[str, str, str]:
    """Split a cloud path into scheme ("gs" or "s3"), bucket and key or prefix."""
    url = urlparse(path)
    if url.scheme not in ("gs", "s3") or not url.netloc:
        raise ValueError(f"Expected gs://bucket/path or s3://bucket/path, got {path}")
    return url.scheme, url.netloc, url.path.strip("/")


# The client libraries are slow to import, so only load the one that's needed.
def _gcs_bucket(bucket: str):
    from google.cloud import storage

    return storage.Client().bucket(bucket)


def _s3_client():
    import boto3

    return boto3.client("s3")


def upload(local_path: str, cloud_path: str):
    scheme, bucket, key = parse_cloud_path(cloud_path)
    if scheme == "gs":
        _gcs_bucket(bucket).blob(key).upload_from_filename(local_path)
    else:
        _s3_client().upload_file(local_path, bucket, key)
    print(f"File {local_path} uploaded to {cloud_path}.")


def download_dir(cloud_path: str, local_dir: str):
    """Download the files directly under cloud_path to local_dir."""
    scheme, bucket, prefix = parse_cloud_path(cloud_path)
    # Without the trailing slash, runs/1 would also match runs/10.
    prefix = prefix + "/" if prefix else ""
    if scheme == "gs":
        blobs = _gcs_bucket(bucket).list_blobs(prefix=prefix, delimiter="/")
        downloads = {blob.name: blob.download_to_filename for blob in blobs}
    else:
        s3 = _s3_client()
        pages = s3.get_paginator("list_objects_v2").paginate(
            Bucket=bucket, Prefix=prefix, Delimiter="/"
        )
        keys = [obj["Key"] for page in pages for obj in page.get("Contents", [])]
        downloads = {
            key: lambda path, key=key: s3.download_file(bucket, key, path)
            for key in keys
        }

    for key, download in downloads.items():
        if key.endswith("/"):
            continue  # a placeholder for an empty directory
        local_path = os.path.join(local_dir, os.path.basename(key))
        download(local_path)
        print(f"File {scheme}://{bucket}/{key} downloaded to {local_path}.")
