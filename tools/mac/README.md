# macOS tools

Small CoreBluetooth and measurement tools used to study the bike. They need macOS with Xcode's command-line
tools; nothing else is installed.

| File | What it does |
|---|---|
| `build.sh` | Builds the Swift tools as tiny `.app` bundles (macOS requires a bundle to use Bluetooth) |
| `xbike_probe.swift` | Scans, connects to the bike's console and dumps its Bluetooth services |
| `xbike_logger.swift` | Guided logging session: tells you what to do, records every notification |
| `xbike_bridge.swift` | Early Mac-based bridge prototype (bike console → standard cycling sensor) |
| `experiments/spindown_phyphox.py` | Guided coast-down runs with a phone on the crank ([phyphox](https://phyphox.org/) remote access) |
| `experiments/spindown_analyse.py` | Fits the brake model and inertia from those runs; produces the power table |
| `experiments/knob_*.py`, `locate_sensor.py` | Earlier experiments: knob position and sensor location with phone sensors |
| `experiments/data/` | The recorded data behind [`docs/findings.md`](../../docs/findings.md) |

**Spoken prompts are in Ukrainian.** The guided scripts talk through macOS text-to-speech with the voice
"Lesya" so that the person on the bike does not need to look at a screen. To use another language, change the
prompt strings and the voice name (`say -v '?'` lists the voices installed on your Mac).
