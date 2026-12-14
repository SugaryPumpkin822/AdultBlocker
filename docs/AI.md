# Domain classifier

Logistic regression over hashed character 3-5 grams of the domain name: 1,048,577 parameters, INT8 weights, 1 MB ONNX file, CPU only.

## Data
[UT1 blacklists](https://dsi.ut-capitole.fr/blacklists/) (Université Toulouse Capitole, F. Prigent), CC BY-SA 4.0, via the github.com/olbat/ut1-blacklists mirror, commit 03501c64.
The model is derived from this data; keep the attribution and license terms when sharing it.
Positives are the `adult` category; negatives are the categories listed in `ai/training/data.py`.
Classes are balanced and split about 80/10/10 by site, so one site never spans two splits.

## Results (test split, 30,755 domains)
| Threshold | Precision | Recall | F1 | False-positive rate |
|---|---|---|---|---|
| 0.50 | 0.990 | 0.947 | 0.968 | 1.08% |
| 0.85 | 0.998 | 0.925 | 0.960 | 0.19% |

Full numbers and confusion matrices: `ai/models/report.json`.

## Limits
- These scores overstate real-world accuracy: classes are balanced, and negatives come from a few narrow categories.
- In a hand check of 50 well-known sites, `paypal.com` (0.94) and `essex.ac.uk` (0.87) scored above 0.85.
- So the default `ai_action` is `review`: the lookup is logged and allowed. `block` is opt-in.
- It sees only the name, never page content.

## Retrain
    pip install -r ai/training/requirements.txt
    git clone https://github.com/olbat/ut1-blacklists
    python ai/training/train.py ut1-blacklists ai/models --majestic majestic_million.csv

`--majestic` is optional and untested. The [Majestic Million](https://majestic.com/reports/majestic-million) (CC BY 3.0) adds popular sites as negatives.
After retraining, update the reference scores in `tests/unit/classifier_test.cpp`.

## Import the full blocklist (more reliable than the model)
    foreach ($f in 0..2) { & "$env:ProgramFiles\PornBlock\pornblockd.exe" import "ut1-blacklists\blacklists\adult\domains.$f" }
About 4.6 million domains. On Linux this took 24 s, used 250 MB of disk, and the proxy started in under 2 s using under 10 MB of RAM (without the classifier).
