# magic -dnull -noconsole check.tcl <folder>: a drawing with its own technology: a rule kept and one broken, the layout out as GDS and read back, and extracted
set dir [lindex $argv end]
proc must { ok what } { if { $ok } { puts "PASS $what" } else { puts "FAIL $what"; exit 1 } }
# (looked for in the box, round all there is: metal too thin is marked beside it)
proc faults { } { box -10 -10 40 40; set n 0; foreach { why where } [drc listall why] { incr n [llength $where]; set ::why $why }; return $n }
tech load scmos
load wide
box 0 0 20 20; paint metal1
select top cell; drc check; drc catchup
must [expr { [faults] == 0 }] "metal as wide as the rule asks"
load thin
box 0 0 1 20; paint metal1
select top cell; drc check; drc catchup
set thin [faults]
must [expr { $thin > 0 }] "and metal too thin is said: [expr { $thin ? $::why : {} }]"
load wide
gds write $dir/wide.gds
must [expr { [file size $dir/wide.gds] > 100 }] "written as GDS, [file size $dir/wide.gds] bytes"
cellname delete wide
gds read $dir/wide.gds
load wide
select top cell
set back [box values]
must [expr { $back eq "0 0 20 20" }] "and read back: $back"
extract path $dir
extract all
must [file exists $dir/wide.ext] "and extracted"
exit 0
