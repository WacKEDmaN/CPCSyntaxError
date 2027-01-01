// Glass, and what it bends
camera { location <0, 2.6, -6> look_at <0, 0.9, 0> angle 50 }
light_source { <-5, 8, -3> color White }
light_source { <5, 6, -8> color rgb 0.35 shadowless }
background { color rgb <0.55, 0.65, 0.8> }
plane { y, 0 pigment { checker color rgb <0.95, 0.9, 0.8>, color rgb <0.55, 0.15, 0.1> scale 0.8 } }
#declare Glass = texture { pigment { color rgbt <0.9, 1, 0.95, 0.94> } finish { diffuse 0.05 ambient 0 phong 1 phong_size 150 } }
sphere { <-1.3, 1, 0>, 1 texture { Glass } interior { ior 1.5 } }
box { <-0.7, 0, -0.7>, <0.7, 1.4, 0.7> texture { pigment { color rgbt <0.6, 0.8, 1, 0.9> } finish { phong 1 diffuse 0.1 } } interior { ior 1.3 } rotate y*30 translate <1.4, 0, -0.2> }
torus { 0.7, 0.22 pigment { color rgb <1, 0.7, 0.1> } finish { reflection 0.3 phong 1 } translate <0, 0.22, -1.7> }
cylinder { <0, 0, 3>, <0, 3, 3>, 0.4 pigment { gradient y color_map { [0 Blue] [1 Yellow] } scale 0.6 } }
