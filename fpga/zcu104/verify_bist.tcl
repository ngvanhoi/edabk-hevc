# Verify the actual routed logic, including RAM inference and ROM contents.
# XSim can return success on $fatal. Require the testbench's success marker.
proc verify_bist {here name} {
    set build [pwd]
    set tb [file normalize [file join $here ../../sim/rtl/tb_zcu104_bist.sv]]
    set glbl [file join $::env(XILINX_VIVADO) data verilog src glbl.v]
    set check [file join $build "${name}_postroute"]
    file mkdir $check
    cd $check
    set failed [catch {
        write_verilog -force -mode funcsim netlist.v
        exec xvlog netlist.v $glbl > compile.log 2>@1
        exec xvlog --sv $tb >> compile.log 2>@1
        exec xelab -L unisims_ver -L unimacro_ver -L secureip --timescale 1ns/1ps \
            --mt 4 tb_zcu104_bist glbl -s gates >> compile.log 2>@1
        exec xsim gates -runall > gate.log 2>@1
        set f [open gate.log r]
        set result [read $f]
        close $f
        if {![regexp -line {^PASS ZCU104 clock, reset and both BIST results} $result] ||
            [regexp -line {^(Fatal:|ERROR:)} $result]} {
            error "Missing or failed BIST result"
        }
    } message]
    cd $build
    if {$failed} {
        error "Post-route verification failed ($message). See compile.log and gate.log in $check"
    }
    puts "PASS ZCU104 functional post-route simulation"
}
