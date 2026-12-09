# Chess vision parity fixtures

Synthetic digital-board frames rendered by `generate.py` from Lichess piece sets
pinned at lila commit `768292f8177523dc4b44698d77b3ad0e62722a3a`:

- `chessnut` by Alexis Luengas, Apache-2.0.
- `fantasy` by Maurizio Monge, MIT.

`expected.json` records what the Python reference adapter
(`scripts/chess_pilot/nn_adapter.py`, OpenCV DNN, `resources/models/square-cnn-v1.onnx`)
located and read in each frame, plus the rendered truth. `fim_chess_vision_tests`
requires the native C++ adapter to agree with it. Both sets were also used to
train the model, so these fixtures test parity and plumbing, not generalization.

Regenerate with a Python environment that has OpenCV, NumPy and Pillow:

```sh
python tests/fixtures/chess_vision/generate.py --pieces /path/to/rasterized-pngs --model resources/models/square-cnn-v1.onnx
```
