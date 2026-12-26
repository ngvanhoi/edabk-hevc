# Timing harness only. The extra registers do not implement AXI flow control.
set input [open hevc_intra.v r]
set ports {}
set connections {}
set signals {}
while {[gets $input line] >= 0} {
    if {![regexp {^(input|output)\s+(\[[0-9]+:0\])?\s*(\w+);} $line -> dir width name]} continue
    if {$name eq "ap_clk"} {
        lappend ports "input ap_clk"
        lappend connections ".ap_clk(ap_clk)"
    } elseif {$dir eq "input"} {
        lappend ports "input $width $name"
        lappend signals "(* DONT_TOUCH = \"yes\" *) reg $width r_$name; always @(posedge ap_clk) r_$name <= $name;"
        lappend connections ".$name\(r_$name\)"
    } else {
        lappend ports "output reg $width $name"
        lappend signals "wire $width w_$name; always @(posedge ap_clk) $name <= w_$name;"
        lappend connections ".$name\(w_$name\)"
    }
}
close $input
set out [open timing_shell.v w]
puts $out "module timing_shell( [join $ports ,] );"
puts $out [join $signals "\n"]
puts $out "hevc_intra dut( [join $connections ,] ); endmodule"
close $out
read_verilog timing_shell.v
