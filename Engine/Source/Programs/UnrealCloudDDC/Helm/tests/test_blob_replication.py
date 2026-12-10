#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Verify blob replication settings in both ConfigMaps. Requires Helm 3 and PyYAML."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

import yaml


class BlobReplicationChartTests(unittest.TestCase):
    def test_idle_timeout_preserves_omission_custom_value_and_null(self):
        chart = Path(__file__).resolve().parents[1] / "UnrealCloudDDC"
        for setting in ({}, {"BlobReadIdleTimeout": "00:05:00"}, {"BlobReadIdleTimeout": None}):
            with self.subTest(setting=setting):
                config = {
                    "S3": {"BucketName": "test-bucket"},
                    "Replication": {
                        "Enabled": True,
                        "Replicators": [{
                            "ReplicatorName": "blobs", "Namespace": "test", "Version": "Blobs",
                            "ConnectionString": "http://source", **setting,
                        }],
                    },
                }
                values = {
                    "global": {
                        "siteName": "test-region", "cloudProvider": "AWS",
                        "awsRegion": "us-east-1", "awsRole": "AssumeRoleWebIdentity",
                    },
                    "config": config,
                    "worker": {"enabled": True, "config": config},
                }
                with tempfile.TemporaryDirectory(prefix="blob-replication-helm-") as directory:
                    inputs = Path(directory) / "values.json"
                    inputs.write_text(json.dumps(values))
                    result = subprocess.run(
                        [os.environ.get("HELM", "helm"), "template", "review", str(chart), "-f", str(inputs)],
                        capture_output=True, text=True, check=False,
                    )
                self.assertEqual(0, result.returncode, result.stderr)
                configs = [document for document in yaml.safe_load_all(result.stdout)
                           if document and document["kind"] == "ConfigMap"
                           and "appsettings.Local.yaml" in document.get("data", {})]
                self.assertEqual(2, len(configs))
                self.assertEqual({False, True}, {config["metadata"]["name"].endswith("-worker") for config in configs})
                for config in configs:
                    settings = yaml.safe_load(config["data"]["appsettings.Local.yaml"])
                    replicator = settings["Replication"]["Replicators"][0]
                    if "BlobReadIdleTimeout" in setting:
                        self.assertIn("BlobReadIdleTimeout", replicator)
                        self.assertEqual(setting["BlobReadIdleTimeout"], replicator["BlobReadIdleTimeout"])
                    else:
                        self.assertNotIn("BlobReadIdleTimeout", replicator)


if __name__ == "__main__":
    unittest.main()
