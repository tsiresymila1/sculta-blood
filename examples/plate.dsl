# The compact dialect: one command per line.
units mm
new plate box 60 40 5 z0 0
bev plate vertical 6 6
sub plate cyl 2.5 12 32 @ 22 12 2 , -22 12 2 , 22 -12 2 , -22 -12 2
add plate cyl 9 14 48 z0 0
sub plate cyl 5 40 48
bev plate seam 1.5 4
