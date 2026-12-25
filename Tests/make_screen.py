"""draws build/screen.png: a chess.com style puzzle page with its real pieces, for the test on windows."""
import os
from PIL import Image, ImageDraw, ImageFont
import fetch_pieces
h = os.path.dirname(os.path.abspath(__file__)); art = fetch_pieces.fetch()['neo']; font = lambda s: ImageFont.load_default(s)
im = Image.new('RGB', (1024, 768), '#302e2b'); d = ImageDraw.Draw(im); s = 70
for r, row in enumerate('4kb1r/p2n1ppp/4q3/4p1B1/4P3/1Q6/PPP2PPP/2KR4'.split('/')):
    c = 0
    for ch in row:
        for p in ('.' * int(ch) if ch.isdigit() else ch):
            x, y = 40 + c * s, 30 + r * s; d.rectangle((x, y, x + s - 1, y + s - 1), fill=['#ebecd0', '#739552'][(r + c) & 1])
            if p != '.': q = Image.open(art[('w' if p.isupper() else 'b') + p.lower()]).convert('RGBA').resize((s, s), Image.LANCZOS); im.paste(q, (x, y), q)
            c += 1
d.rectangle((620, 30, 1003, 589), fill='#262421'); d.text((770, 42), 'Puzzles', font=font(20), fill='white')
d.rounded_rectangle((710, 100, 988, 176), 10, fill='white'); d.text((724, 112), 'White to Move. Find the\ncheckmate in 2!', font=font(18), fill='#312e2b', spacing=8)
d.text((636, 208), 'Rating 1532', font=font(15), fill='#bbbbbb'); d.rounded_rectangle((636, 256, 988, 302), 8, fill='#81b64c'); d.text((790, 268), 'Hint', font=font(17), fill='white')
os.makedirs(f'{h}/../build', exist_ok=True); im.save(f'{h}/../build/screen.png')
