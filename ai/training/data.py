"""Dataset loading, validation, de-duplication and leakage-free splitting."""
import csv
import hashlib
import random
import re
from pathlib import Path

BUCKETS = 1 << 20
VALID = re.compile(r"^(?=.{1,253}$)([a-z0-9_]([a-z0-9_-]{0,61}[a-z0-9_])?\.)+[a-z0-9_-]*[a-z][a-z0-9_-]*$")
# UT1 categories used as "not adult". Categories that often overlap adult content
# (dating, proxy, redirector, blog, forums, chat, filehosting, webhosting) are left out.
BENIGN = ["audio-video", "bank", "cooking", "download", "financial", "games", "jobsearch",
          "liste_blanche", "liste_bu", "press", "radio", "shopping", "sports", "translation", "webmail"]
SECOND_LEVEL = {"co", "com", "net", "org", "ac", "gov", "edu"}


def normalize(name):
    name = name.strip().lower().rstrip(".")
    return name if VALID.match(name) else None


def read_category(root, category):
    files = sorted((Path(root) / "blacklists" / category).glob("domains*"))
    if not files:
        raise FileNotFoundError(f"UT1 category missing: {category}")
    for file in files:
        with file.open(encoding="utf-8", errors="replace") as lines:
            yield from filter(None, map(normalize, lines))


def site(domain):
    """Approximate registrable domain, so one site never spans two splits."""
    parts = domain.split(".")
    n = 3 if len(parts) > 2 and len(parts[-1]) == 2 and parts[-2] in SECOND_LEVEL else 2
    return ".".join(parts[-n:])


def split_of(domain):
    bucket = hashlib.sha256(site(domain).encode()).digest()[0]
    return "train" if bucket < 205 else "validation" if bucket < 230 else "test"  # ~80/10/10


def load(ut1, majestic=None, seed=1):
    adult = set(read_category(ut1, "adult"))
    adult_sites = {site(d) for d in adult}
    benign = {d for c in BENIGN for d in read_category(ut1, c)}
    if majestic:
        with open(majestic, encoding="utf-8", newline="") as f:
            benign.update(filter(None, (normalize(row["Domain"]) for row in csv.DictReader(f))))
    # Label conflicts: anything sharing a site with the adult list is not a safe negative.
    benign = {d for d in benign if d not in adult and site(d) not in adult_sites}
    if not benign or not adult:
        raise ValueError("both classes need examples")
    rng = random.Random(seed)
    n = min(len(adult), len(benign))  # balanced classes
    rows = [(d, 1) for d in rng.sample(sorted(adult), n)] + [(d, 0) for d in rng.sample(sorted(benign), n)]
    rng.shuffle(rows)
    splits = {"train": [], "validation": [], "test": []}
    for domain, label in rows:
        splits[split_of(domain)].append((domain, label))
    return splits


def features(domain):
    """Hashed character 3-5 grams (FNV-1a 32). The C++ side must match this exactly."""
    text = f"^{domain}$".encode()
    found = set()
    for n in (3, 4, 5):
        for i in range(len(text) - n + 1):
            h = 2166136261
            for byte in text[i:i + n]:
                h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
            found.add(h % BUCKETS)
    return sorted(found)
