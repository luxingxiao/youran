"""Regenerate the Chinese UI font using lv_font_conv and the pinned LVGL assets."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
assets = Path("managed_components/lvgl__lvgl/scripts/built_in_font")
output = Path("components/brookesia_core/src/fonts/lv_font_zh_cn_20.c")
characters = set("·•°—…")
for lead in range(0xA1, 0xF8):
    for trail in range(0xA1, 0xFF):
        characters.update(bytes([lead, trail]).decode("gb2312", errors="ignore"))

subprocess.run([
    "lv_font_conv", "--format", "lvgl", "--size", "20", "--bpp", "4",
    "--font", str(assets / "SourceHanSansSC-Normal.otf"), "-r", "0x20-0x7E",
    "--symbols", "".join(sorted(characters)), "--no-kerning",
    "--lv-fallback", "lv_font_montserrat_20", "-o", str(output),
], cwd=root, check=True)
font = root / output
font.write_bytes(font.read_bytes().rstrip() + b"\n")
