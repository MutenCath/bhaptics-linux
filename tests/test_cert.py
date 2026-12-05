"""SDK2 certificate generation: SANs and the `vestctl cert` helper."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import player_daemon as pd
import vestctl as vst


class CertTest(unittest.TestCase):
    def setUp(self):
        if not shutil.which("openssl"):
            self.skipTest("openssl not installed")
        self.tmp = Path(tempfile.mkdtemp(prefix="bhaptics-cert-"))
        self.cert = self.tmp / "sdk2_cert.pem"
        self.key = self.tmp / "sdk2_key.pem"

    def test_generated_cert_has_subject_alt_names(self):
        self.assertTrue(pd.ensure_sdk2_cert(self.cert, self.key))
        self.assertTrue(self.cert.is_file())
        self.assertTrue(self.key.is_file())
        done = subprocess.run(
            ["openssl", "x509", "-in", str(self.cert), "-noout",
             "-ext", "subjectAltName"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("127.0.0.1", done.stdout)
        self.assertIn("localhost", done.stdout)

    def test_generation_is_idempotent(self):
        self.assertTrue(pd.ensure_sdk2_cert(self.cert, self.key))
        before = self.cert.read_bytes()
        self.assertFalse(pd.ensure_sdk2_cert(self.cert, self.key))
        self.assertEqual(self.cert.read_bytes(), before)

    def test_vestctl_cert_text_reports_the_san(self):
        pd.ensure_sdk2_cert(self.cert, self.key)
        text = vst.cert_text(self.cert)
        self.assertIn("127.0.0.1", text)
        self.assertIn("DNS:localhost", text)
