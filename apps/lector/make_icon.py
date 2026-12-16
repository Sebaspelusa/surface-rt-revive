"""Genera lector.ico: un librito abierto (portada roja, paginas con texto)."""
from PIL import Image, ImageDraw

S = 256
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)

# portada (ambas tapas)
d.polygon([(24, 62), (128, 90), (128, 214), (24, 186)], fill=(168, 38, 42, 255))
d.polygon([(232, 62), (128, 90), (128, 214), (232, 186)], fill=(168, 38, 42, 255))
# paginas
d.polygon([(36, 70), (122, 94), (122, 202), (36, 178)], fill=(250, 246, 235, 255))
d.polygon([(220, 70), (134, 94), (134, 202), (220, 178)], fill=(250, 246, 235, 255))
# lomo central
d.line([(128, 90), (128, 214)], fill=(120, 26, 30, 255), width=5)
# lineas de texto en las paginas
gris = (120, 118, 110, 255)
for i in range(5):
    y0 = 104 + i * 18
    d.line([(48, y0), (110, y0 + 8)], fill=gris, width=5)
    d.line([(146, y0 + 8), (208, y0)], fill=gris, width=5)

img.save("lector.ico", sizes=[(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)])
print("lector.ico creado")
