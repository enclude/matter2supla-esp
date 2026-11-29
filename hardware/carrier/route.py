# Trasowanie ręczne (wykonywane w gen_pcb.py). Warstwy: F, B; track(net, warstwa, punkty, szerokość); via(net, x, y).
# --- zasilanie: USB-C VBUS (dwa skrajne zestawy padów) -> szyna +5V (F.Cu, x = TRUNK_X) ---
v1 = (31.45, 72.305); v2 = (36.35, 72.305)
track("+5V", F, [v1, (31.45, 67.8)], 0.4); via("+5V", 31.45, 67.8)
track("+5V", B, [(31.45, 67.8), (TRUNK_X, 67.8)], 0.8); via("+5V", TRUNK_X, 67.8)
track("+5V", F, [v2, (36.35, 70.5), (TRUNK_X, 70.5), (TRUNK_X, 47.0)], 0.6)
for ref, pin, y in (("C1", "1", 66.3), ("C2", "1", 62.4), ("R7", "1", 55.6)):
    x, yy = pp(ref, pin); track("+5V", F, [(x, yy), (TRUNK_X, yy)], 0.5)
x, yy = pp("D3", "1"); track("+5V", F, [(x, yy), (TRUNK_X, yy)], 0.8)      # D3 katoda
x, yy = pp("D1", "2"); track("+5V", F, [(x, yy), (TRUNK_X, yy)], 0.8)      # D1 anoda
# --- CC1/CC2 ---
track("CC1", F, [(32.65, 72.305), pp("R1", "1")], 0.25)
track("CC2", F, [(35.65, 72.305), (35.65, 71.4), pp("R2", "1")], 0.25)
# --- VIN: J2.1 -> anoda D3; LED ---
track("VIN", F, [pp("D3", "2"), (pp("D3", "2")[0], 60.6), pp("J2", "1")], 0.6)
track("LED_A", F, [pp("D4", "2"), pp("R7", "2")], 0.3)
# --- 5V do devkitów ---
x, yy = pp("D2", "1"); track("5V_C5", F, [(x, yy), pp("SK3", "14")], 0.8)    # D2 katoda -> C5 5V
x, yy = pp("D1", "1")
track("5V_S3", F, [(x, yy), (8.0, yy), (8.0, pin_y(21)), pp("SK1", "21")], 0.4)
# --- sygnały S3 <-> C5 (B.Cu, 0.25 mm), rezystory szeregowe w pasie między devkitami ---
VLX, VRX = 31.2, 36.3
def s3_side(net, s3pin, row_ref):
    yc = ROWS[row_ref]; yp = pin_y(s3pin)
    track(net, B, [(XL1, yp), (10.0, yp), (10.0, yc), (VLX, yc)], 0.25)
    via(net, VLX, yc)
    left_pad = "1" if row_ref in ("R3", "R5", "R6") else "2"
    track(net, F, [(VLX, yc), pp(row_ref, left_pad)], 0.25)
def c5_via(net, row_ref):
    yc = ROWS[row_ref]
    right_pad = "2" if row_ref in ("R3", "R5", "R6") else "1"
    via(net, VRX, yc); track(net, F, [pp(row_ref, right_pad), (VRX, yc)], 0.25)
    return yc
s3_side("S3_IO4", 4, "R5");  yc = c5_via("C5_RST", "R5")
track("C5_RST", B, [(VRX, yc), (VRX, pin_y(2)), pp("SK3", "2")], 0.25)
s3_side("S3_IO5", 5, "R6");  yc = c5_via("C5_IO28_BOOT", "R6")
track("C5_IO28_BOOT", B, [(VRX, yc), (46.5, yc)], 0.25); via("C5_IO28_BOOT", 46.5, yc)
track("C5_IO28_BOOT", F, [(46.5, yc), (46.5, pin_y(11)), pp("SK4", "11")], 0.25)
s3_side("S3_IO17_RX", 10, "R4"); yc = c5_via("C5_IO11_TX", "R4")
track("C5_IO11_TX", B, [(VRX, yc), (55.5, yc), (55.5, pin_y(2)), pp("SK4", "2")], 0.25)
s3_side("S3_IO18_TX", 11, "R3"); yc = c5_via("C5_IO12_RX", "R3")
track("C5_IO12_RX", B, [(VRX, yc), (57.5, yc), (57.5, pin_y(3)), pp("SK4", "3")], 0.25)
# --- przelotki zszywające masę ---
for (x, y) in [(16, 45), (16, 28), (16, 66), (53, 45), (53, 62), (53, 28), (47, 74), (61, 74), (22, 74), (10, 74), (33.9, 30), (33.9, 8)]:
    via("GND", x, y)
