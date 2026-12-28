; made by tools/make_flightland.py
FL_LEVELS equ 6
FL_CELL equ 128
FL_TX equ 63
FL_TY equ 83
FL_BLOCKS equ 518
FL_NFIELDS equ 16
; an airfield: x y of the threshold (4 each, m x 256), height (2, m x 16), heading (2, 65536 a turn, 0 east,
;   anticlockwise), length (2, m), its middle x y (2 each, units of 16 m), code (4), name (16, 0 at its end)
fl_fields:
  dw 43241,917, 26136,1216, 40, 11066, 1739, 14707, 19506
  db "YPMQ", "PORT MACQUARIE", 0, 0, 0
  dw 35900,790, 19413,1021, 143, 8249, 1486, 12678, 16371
  db "YTRE", "TAREE", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 27005,777, 45109,885, 63, 5318, 1553, 12477, 14192
  db "YFST", "FORSTER", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 24194,174, 31459,959, 3620, 59732, 1386, 2823, 15330
  db "YSCO", "SCONE", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 54266,309, 46289,713, 733, 27722, 942, 4934, 11431
  db "YSGT", "SINGLETON", 0, 0, 0, 0, 0, 0, 0, 0
  dw 2433,539, 37241,633, 142, 58199, 3059, 8694, 10077
  db "YWLM", "WILLIAMTOWN RAAF", 0
  dw 59288,416, 3071,670, 411, 6076, 1275, 6700, 10740
  db "YMND", "MAITLAND", 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 1653,362, 54109,632, 1011, 14830, 1097, 5796, 10155
  db "YCNK", "CESSNOCK", 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 58070,472, 48958,512, 56, 1439, 881, 7589, 8207
  db "YLMQ", "LAKE MACQUARIE", 0, 0, 0
  dw 22181,396, 7,439, 155, 42526, 1193, 6321, 6996
  db "YWVA", "WARNERVALE", 0, 0, 0, 0, 0, 0, 0
  dw 12082,154, 56893,280, 306, 62451, 2260, 2530, 4474
  db "YSRI", "RICHMOND RAAF", 0, 0, 0, 0
  dw 57688,231, 7723,143, 75, 59427, 1428, 3744, 2267
  db "YSBK", "BANKSTOWN", 0, 0, 0, 0, 0, 0, 0, 0
  dw 49516,300, 22463,138, 78, 51408, 3876, 4837, 2098
  db "YSSY", "SYDNEY", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 46929,126, 17733,155, 1487, 5454, 3731, 2125, 2540
  db "YSWS", "WESTERN SYDNEY", 0, 0, 0
  dw 60233,124, 35091,92, 1089, 37302, 1171, 1968, 1466
  db "YSCN", "CAMDEN", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
  dw 17067,874, 37639,1120, 52, 58347, 1012, 14009, 17911
  db "YCMH", "CAMDEN HAVEN", 0, 0, 0, 0, 0
