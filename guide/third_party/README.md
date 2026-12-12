# Third-party code for the guide

| File | Library | Version | Source | Licence | Used for |
|---|---|---|---|---|---|
| `qrcodegen.py` | QR Code generator library (Python), Project Nayuki | commit `9a217d44` (2026-11-03), the last to touch `python/qrcodegen.py`; fetched 2026-12-11 | https://github.com/nayuki/QR-Code-generator (`python/qrcodegen.py`; home page https://www.nayuki.io/page/qr-code-generator-library) | MIT, Project Nayuki: the full text is in the file's own header | The guide's QR codes of its own address (`guide/qr.py`) |

- **Unmodified.** SHA-256 `d09f22750a8d5adfb1643e64c5cd7071b8f02c1d04858f814ca9a7cc6f1f0b23`, the same bytes as
  `https://raw.githubusercontent.com/nayuki/QR-Code-generator/9a217d443937f60cc56c1458c39a211d7f2d3af5/python/qrcodegen.py`.
- Needs Python 3.10 or later (it uses `match`). Standard library only.
- To update: fetch the file again, read it, replace it whole, and update the commit and SHA-256 here; then run
  `python3 guide/qr_check.py`.
