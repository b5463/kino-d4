import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import print_worker
from print_worker import NOZZLE_MAX, NOZZLE_MIN, Worker, main, parse_nozzle_temp


class NozzleRangeTests(unittest.TestCase):
    def test_accepts_whole_degrees_inside_the_range(self):
        self.assertEqual((NOZZLE_MIN, NOZZLE_MAX), (180, 280))
        self.assertEqual(parse_nozzle_temp("180"), 180)
        self.assertEqual(parse_nozzle_temp("230"), 230)
        self.assertEqual(parse_nozzle_temp("280"), 280)
        self.assertEqual(parse_nozzle_temp(245), 245)

    def test_refuses_everything_else(self):
        for value in ("179", "281", "0", "-230", "2300", "230.5", "230.0", "", "abc", "nan", 230.5, 500, True, None):
            with self.subTest(value=value):
                with self.assertRaisesRegex(ValueError, "180 to 280"):
                    parse_nozzle_temp(value)

    def test_worker_refuses_an_out_of_range_target(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            gcode = root / "part.gcode"
            gcode.write_text("G1 E1\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                Worker("COM1", gcode, root / "state.json", root / "control.json", 500, True)

    def run_main(self, root: Path, nozzle: str):
        gcode = root / "part.gcode"
        gcode.write_text("G1 E1\n", encoding="utf-8")
        argv = [
            "--port", "COM1",
            "--file", str(gcode),
            "--state", str(root / "state.json"),
            "--control", str(root / "control.json"),
            "--nozzle-temp", nozzle,
        ]
        # The worker class is replaced, so no serial port is ever opened.
        with patch.object(print_worker, "Worker") as worker, patch("builtins.print"):
            code = main(argv)
        return code, worker

    def test_main_writes_an_error_state_instead_of_starting(self):
        for nozzle in ("500", "0", "230.5", "hot"):
            with self.subTest(nozzle=nozzle), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                code, worker = self.run_main(root, nozzle)
                self.assertEqual(code, 2)
                worker.assert_not_called()
                state = json.loads((root / "state.json").read_text(encoding="utf-8"))
                self.assertEqual(state["status"], "error")
                self.assertEqual(state["nozzle_interlock"], "locked")
                self.assertIn("180 to 280", state["message"])

    def test_main_passes_a_valid_target_through_as_an_int(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            code, worker = self.run_main(root, "245")
            self.assertEqual(code, 0)
            self.assertEqual(worker.call_args.args[4], 245)
            self.assertIs(type(worker.call_args.args[4]), int)
            self.assertFalse((root / "state.json").exists())


if __name__ == "__main__":
    unittest.main()
