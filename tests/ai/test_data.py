import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "ai" / "training"))
import data  # noqa: E402


class DataTests(unittest.TestCase):
    def test_normalize(self):
        self.assertEqual(data.normalize(" WWW.Example.COM. "), "www.example.com")
        for bad in ("", "a b.com", "1.2.3.4", "http://a.com", "com", "-a.com"):
            self.assertIsNone(data.normalize(bad), bad)

    def test_one_site_stays_in_one_split(self):
        self.assertEqual(data.split_of("a.shop.co.uk"), data.split_of("b.shop.co.uk"))

    def test_features_are_stable_and_bounded(self):
        f = data.features("example.com")
        self.assertEqual(f, data.features("example.com"))
        self.assertTrue(all(0 <= i < data.BUCKETS for i in f))

    def test_conflicting_labels_are_removed(self):
        with tempfile.TemporaryDirectory() as d:
            for c in ["adult", *data.BENIGN]:
                folder = Path(d, "blacklists", c)
                folder.mkdir(parents=True)
                (folder / "domains").write_text("bad.test\n" if c == "adult" else "sub.bad.test\ngood.test\ngood.test\n")
            rows = [r for s in data.load(d).values() for r in s]
            self.assertEqual(sorted(rows), [("bad.test", 1), ("good.test", 0)])


if __name__ == "__main__":
    unittest.main()
