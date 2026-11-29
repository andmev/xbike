import sys
from pathlib import Path

HIL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HIL))
sys.path.insert(0, str(HIL.parents[1] / "tools" / "fw"))
