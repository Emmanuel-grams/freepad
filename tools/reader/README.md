# The small formula reader

`src/math/reader.bin` holds the numbers of a network with 3.8 million of them (4 MB). It reads math written by hand and
printed math, from a picture with white lines on black. `src/math/mathnet.cpp` runs it, without any library.

It was taught with formulas that were made up: by hand, put together from single signs that people wrote; printed, set in
the fonts of a Windows PC. No picture of a real formula was used.

| | |
|---|---|
| `prep.py` | single signs from the collections below, as lines, into `glyphs.pkl` |
| `gen.py` | makes up formulas and draws them; run it to see some (`sample.png`) |
| `train.py <steps> <seed> [start.pt]` | teaches the network (PyTorch, a graphics card, one to two hours) |
| `export.py net.pt reader.bin` | writes its numbers as Freepad reads them |

The collections go into a folder (`READER_DATA`, or this one):

- `hwrt/` HWRT database of handwritten symbols, Martin Thoma and Daniel Kirsch, Open Database License 1.0,
  https://zenodo.org/records/50022
- `uji/ujipenchars2.txt` UJI Pen Characters (Version 2), F. Prat, M. J. Castro, D. Llorens, A. Marzal, J. M. Vilar, CC BY 4.0,
  https://archive.ics.uci.edu/dataset/177
- `pendigits/` Pen-Based Recognition of Handwritten Digits, E. Alpaydin and F. Alimoglu, CC BY 4.0 (`orig.tra`, `orig.tes`),
  https://archive.ics.uci.edu/dataset/81
- `emnist/gzip/` EMNIST, G. Cohen, S. Afshar, J. Tapson, A. van Schaik, from NIST's Special Database 19,
  https://www.nist.gov/itl/products-and-services/emnist-dataset
- `fonts/` KaTeX's fonts (OFL/MIT), Latin Modern Math and Fira Math, besides those of Windows; only drawn with
