// Columns in the water at sunset
camera { location <2.5, 1.7, -8> look_at <0, 1.6, 2> angle 55 }
light_source { <-14, 7, 16> color rgb <1.3, 0.9, 0.55> }
light_source { <6, 8, -10> color rgb <0.35, 0.35, 0.5> shadowless }
sky_sphere { pigment { gradient y color_map { [0 color rgb <1, 0.6, 0.3>] [1 color rgb <0.15, 0.15, 0.5>] } } }
fog { distance 45 color rgb <0.95, 0.6, 0.4> }
plane { y, 0 pigment { color rgb <0.03, 0.1, 0.16> } finish { reflection 0.6 phong 0.5 } normal { bumps 0.12 scale 0.5 } }
#declare Stone = texture { pigment { marble color rgb <0.9, 0.85, 0.75>, color rgb <0.6, 0.5, 0.42> turbulence 1.2 } finish { phong 0.2 } }
#declare Column = union {
  cylinder { <0, 0, 0>, <0, 3, 0>, 0.35 }
  box { <-0.55, 3, -0.55>, <0.55, 3.3, 0.55> }
  box { <-0.55, -1, -0.55>, <0.55, 0.25, 0.55> }
}
#for (I, 0, 3)
  object { Column texture { Stone } translate <-2, 0, I * 3> }
  object { Column texture { Stone } translate <2, 0, I * 3> }
#end
sphere { <0, 1.1, 2>, 0.8 pigment { color rgb <1, 0.85, 0.4> } finish { diffuse 0.3 reflection 0.6 phong 1 phong_size 90 } }
