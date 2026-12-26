`timescale 1ns/1ps
module bench;
  bit ap_clk, ap_rst_n, ap_start;
  always #2 ap_clk = !ap_clk;
  wire ap_done, residual_TVALID, residual_TLAST;
  wire [15:0] residual_TDATA;
  logic [7:0] log2_size, mode;
  hevc_intra dut(.ap_clk, .ap_rst_n, .ap_start, .ap_done, .mode, .log2_size, .residual_TVALID, .residual_TLAST, .residual_TDATA, .above_q0(8'd128), .above_q1(8'd128),
      .left_r_q0(8'd128), .left_r_q1(8'd128), .original_q0(8'd100),
      .luma(1'b1), .strong_r(1'b1), .smoothing(1'b1), .residual_TREADY(1'b1));
  int ticks, count, started, lo, hi, total;
  always @(posedge ap_clk) begin
    ticks <= ticks+1;
    if (ticks>150000) $fatal(1,"timeout");
    if (ap_start) begin
      started <= ticks;
      count <= 0;
    end
    if (residual_TVALID) begin
      if (residual_TDATA !== 16'hffe4 || residual_TLAST !== (count+1==(1<<(2*log2_size))))
        $fatal(1,"bad residual mode=%d count=%d",mode,count);
      count <= count+1;
    end
  end
  initial begin
    repeat(5) @(negedge ap_clk);
    ap_rst_n=1;
    for(log2_size=2;log2_size<=5;log2_size++) begin
      lo=9999; hi=0; total=0;
      for(mode=0;mode<35;mode++) begin
        @(negedge ap_clk);
        ap_start=1;
        @(negedge ap_clk);
        ap_start=0;
        while(!ap_done) @(negedge ap_clk);
        if(ticks-started<lo) lo=ticks-started;
        if(ticks-started>hi) hi=ticks-started;
        total+=ticks-started;
        @(negedge ap_clk);
        if(count!=(1<<(2*log2_size))) $fatal(1,"wrong size %d",count);
      end
      $display("SIZE %d MIN %d MAX %d AVG %f",1<<log2_size,lo,hi,total/35.0);
    end
    $display("BENCH PASS");
    $finish;
  end
endmodule
