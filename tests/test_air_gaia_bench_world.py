import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import air_gaia_bench_world as world


class BenchWorld(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        stage=Path(self.tmp.name).resolve()
        started=patch.object(world,"STAGE",stage)
        started.start()
        self.addCleanup(started.stop)
        self.out=stage/"capture43-gaia-headless-shadow-bench-fixture"
        self.out.mkdir()
        (self.out/"headless-control-ready.json").write_text("{}")
        (self.out/"gaia-observe-07.png").touch()
        self.preview="AIR_GAIA_PREVIEW id=7 frame=8510 diagnostic_only=1"
        self.arm="gaia-shadow-bench armed=1 points=600:635,614:636 roi_verified=0"
        self.configure(self.arm,world.CHECKPOINT,self.preview)

    def configure(self,*lines):
        (self.out/"play.log").write_text("\n".join(lines)+"\n")

    def test_latest_preview_after_load_exact_tuple_only(self):
        world.issue(self.out,7)
        self.assertEqual((self.out/"gaia-bench-world.request").read_text(),"7 8510 world-not-omega\n")
        with self.assertRaises(FileExistsError):
            world.issue(self.out,7)

    def test_reject_unarmed_or_missing_payload(self):
        for lines in ((self.arm,self.preview),(world.CHECKPOINT,self.preview)):
            self.configure(*lines)
            with self.assertRaises(ValueError):
                world.issue(self.out,7)

    def test_reject_older_actual_frame(self):
        self.configure(self.arm,world.CHECKPOINT,self.preview,"AIR_GAIA_PREVIEW id=8 frame=8520 diagnostic_only=1")
        with self.assertRaises(ValueError):
            world.issue(self.out,7)

    def test_reject_no_actual_image_or_closed_session(self):
        (self.out/"gaia-observe-07.png").unlink()
        with self.assertRaises(ValueError):
            world.issue(self.out,7)
        (self.out/"gaia-observe-07.png").touch()
        (self.out/"receipt.json").touch()
        with self.assertRaises(ValueError):
            world.issue(self.out,7)

    def test_reject_preview_prior_to_payload(self):
        self.configure(self.arm,self.preview,world.CHECKPOINT)
        with self.assertRaises(ValueError):
            world.issue(self.out,7)
