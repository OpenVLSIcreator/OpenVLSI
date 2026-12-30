# A memory's straps (Metal4) and the chip's (TopMetal1) both run up and down: Metal5 across joins them. A supply of a memory may run along 19 um of it
# only (VDDARRAY! of the 64 x 64), and each must be crossed.
define_pdn_grid -name {memories} -voltage_domains {CORE} -macro -cells {MEMORIES} -grid_over_boundary
add_pdn_stripe -grid {memories} -layer {Metal5} -width {2.0} -pitch {16.0} -offset {4.0}
add_pdn_connect -grid {memories} -layers {Metal4 Metal5}
add_pdn_connect -grid {memories} -layers {Metal5 TopMetal1}
