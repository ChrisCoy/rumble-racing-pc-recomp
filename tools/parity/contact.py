"""Contact sheet: native (left) vs PS2 (right) for every shot of a run, 2 pairs per row, small thumbnails."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw
sys.path.insert(0, str(Path(__file__).resolve().parent))
from compare_video import load_native, load_ps2  # noqa: E402

nat, ps2, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
pat = sys.argv[4] if len(sys.argv) > 4 else "*"
tw, th = 213, 149
names = sorted(p.stem for p in (nat / "shots").glob(f"{pat}.png"))
cols = 2
rows = (len(names) + cols - 1) // cols
sheet = Image.new("RGB", (cols * (2 * tw + 8), rows * (th + 14)), (40, 40, 40))
d = ImageDraw.Draw(sheet)
for i, n in enumerate(names):
    x, y = (i % cols) * (2 * tw + 8), (i // cols) * (th + 14)
    sheet.paste(Image.fromarray(load_native(nat / "shots" / f"{n}.png").astype("uint8")).resize((tw, th)), (x, y + 14))
    c = sorted((ps2 / "shots").glob(f"{n}@*.png"))
    if c:
        sheet.paste(Image.fromarray(load_ps2(c[0]).astype("uint8")).resize((tw, th)), (x + tw, y + 14))
    d.text((x + 2, y + 1), n, fill=(255, 255, 0))
sheet.save(out)
print(out, len(names))
