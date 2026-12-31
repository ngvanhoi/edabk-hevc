`timescale 1ns/1ps
module ctu_refs_tb;
    bit clk, rst_n, frame_valid, ref_ready, rec_valid, rec_last, decision_valid, accept_ctu;
    logic [12:0] frame_width, frame_height;
    logic [31:0] rec_data, pixels[0:1535];
    logic [3:0] rec_keep, masks[0:1535];
    logic [15:0] golden[0:258];
    wire frame_ready, ctu_done, frame_done, error, ref_valid, ref_last, rec_ready, decision_ready;
    wire [11:0] ctu_x, ctu_y;
    wire [6:0] ctu_w, ctu_h;
    wire [1:0] ref_comp, ref_available;
    wire [7:0] ref_index;
    wire [15:0] ref_data;
    ctu_refs dut(.*);
    always #2 clk=!clk;

    int fd, out_fd, frames, tick, total, total_rec, total_refs, retries, waits;
    int fw, fh, x, y, w, h, words, started, first, previous, before_wait, attempt;
    bit stress, frozen, measuring;
    logic [31:0] rng=32'h3115ab1e;
    wire [28:0] beat = {ref_last,ref_comp,ref_index,ref_available,ref_data};
    logic [28:0] held;
    always @(posedge clk) begin
        tick++;
        if (tick>12000000) $fatal(1,"timeout ctu=%0d tick=%0d",total,tick);
        rng = rng ^ (rng<<13);
        rng = rng ^ (rng>>17);
        rng = rng ^ (rng<<5);
        if (!rst_n) frozen=0;
        else begin
            if (frozen && (ref_valid!==1 || beat!==held))
                $fatal(1,"unstable reference at tick %0d",tick);
            frozen=ref_valid && !ref_ready;
            held=beat;
            if (measuring) begin
                if (error!==0 || $isunknown({frame_ready,ref_valid,rec_ready,decision_ready,ctu_done,frame_done}))
                    $fatal(1,"control error at tick %0d",tick);
                if (frozen) waits++;
                if (ref_valid && ref_ready) total_refs++;
                if (rec_valid && rec_ready) total_rec++;
            end
        end
    end

    // Drive at falling edges. All waits are bounded by the global watchdog.
    task automatic reset_dut;
        rst_n=0; frame_valid=0; rec_valid=0; decision_valid=0; ref_ready=0;
        for (int j=0;j<3;j++) @(negedge clk);
        if (ref_valid!==0 || ctu_done!==0 || frame_done!==0 || error!==0)
            $fatal(1,"reset failed");
        rst_n=1;
        @(negedge clk);
    endtask
    task automatic start_frame(input int width,height);
        if (frame_ready!==1) $fatal(1,"frame not accepted");
        frame_width=width; frame_height=height; frame_valid=1;
        @(negedge clk);
        frame_valid=0;
    endtask
    task automatic expect_fault;
        for (int j=0;j<4;j++) begin
            if (error!==1 || {ref_valid,frame_ready,rec_ready,decision_ready,ctu_done,frame_done}!==0)
                $fatal(1,"fault not latched");
            @(negedge clk);
        end
        reset_dut();
    endtask
    task automatic bad_packets;
        start_frame(0,64); expect_fault();
        start_frame(64,3); expect_fault();
        start_frame(4098,2); expect_fault();
        start_frame(64,64);
        for (int j=0;j<12;j++) @(negedge clk);
        if (!ref_valid) $fatal(1,"missing stalled header");
        reset_dut();
        for (int test=0; test<5; test++) begin
            start_frame(2,2);
            ref_ready=1;
            while (!rec_ready) @(negedge clk);
            ref_ready=0;
            // Two Y rows plus one Cb and one Cr. Test bad byte mask,
            // early TLAST, missing TLAST, reset during load and commit.
            for (int i=0;i<4;i++) begin
                rec_valid=1;
                rec_data='1;
                rec_keep=test==0 ? 4'hf : i<2 ? 4'h3 : 4'h1;
                rec_last=test==1 || (test==4 && i==3);
                @(negedge clk);
                if (error || test==3) break;
            end
            rec_valid=0;
            if (test<3) expect_fault();
            else begin
                if (test==4) begin
                    if (!decision_ready) $fatal(1,"expected decision");
                    decision_valid=1; accept_ctu=1;
                    @(negedge clk);
                    decision_valid=0;
                    for (int j=0;j<68;j++) @(negedge clk);
                end
                reset_dut();
            end
        end
        $display("PASS protocol faults and resets");
    endtask

    task automatic get_ctu(input int ax,ay);
        int pw,ph;
        if ($fscanf(fd,"%d %d %d %d",x,y,w,h)!=4 || x!=ax || y!=ay ||
            w!=(fw-x<64?fw-x:64) || h!=(fh-y<64?fh-y:64))
            $fatal(1,"malformed CTU %0d",total);
        for (int i=0;i<259;i++)
            if ($fscanf(fd,"%h",golden[i])!=1 || $isunknown(golden[i])) $fatal(1,"bad reference");
        words=0;
        for (int c=0;c<3;c++) begin
            pw=c?w/2:w; ph=c?h/2:h;
            for (int j=0;j<ph;j++) for (int i=0;i<pw;i+=4) begin
                if ($fscanf(fd,"%h",pixels[words])!=1 || $isunknown(pixels[words]))
                    $fatal(1,"bad reconstruction");
                masks[words]=pw-i>=4 ? 15 : (1<<(pw-i))-1;
                words++;
            end
        end
    endtask

    task automatic run_ctu(input bit retry);
        int c,k,limit;
        bit left_ok,top_ok;
        if (retry) retries++;
        while (!ref_valid) @(negedge clk);
        if (attempt==0) started=tick;
        if (!x && !y && !attempt) first=tick;
        if (stress && (total%11)==0) begin
            ref_ready=0;
            for (int j=0; j<512; j++) @(negedge clk);
        end
        for (int i=0;i<259;) begin
            if ({ctu_x,ctu_y,ctu_w,ctu_h}!=={x[11:0],y[11:0],w[6:0],h[6:0]} || !ref_valid)
                $fatal(1,"bad raster position ctu=%0d",total);
            c=i<129?0:i<194?1:2;
            k=c==0?i:c==1?i-129:i-194;
            limit=c==0?1:2;
            left_ok=x>0 && (k==0 ? y>0 : k<=h/limit);
            top_ok=y>0 && (k==0 ? x>0 : k<=(fw-x)/limit);
            if (beat!=={i==258,c[1:0],k[7:0],left_ok,top_ok,golden[i]})
                $fatal(1,"seed=3115ab1e ctu=%0d x=%0d y=%0d plane=%0d k=%0d tick=%0d expected=%h actual=%h",
                       total,x,y,c,k,tick,{i==258,c[1:0],k[7:0],left_ok,top_ok,golden[i]},beat);
            ref_ready=!stress || rng[2:0]!=0;
            if (ref_ready) begin
                if (!retry) $fdisplay(out_fd,"%04h",ref_data);
                i++;
            end
            @(negedge clk);
        end
        ref_ready=0;
        for (int i=0;i<words;) begin
            if (rec_ready!==1 || ref_valid || ctu_done || frame_done) $fatal(1,"wrong load state");
            rec_valid=!stress || rng[3:0]!=0;
            rec_keep=masks[i];
            rec_last=i==words-1;
            rec_data=retry ? ~pixels[i] : pixels[i];
            if (rec_valid) i++;
            @(negedge clk);
        end
        rec_valid=0;
        if (stress) begin
            for (int j=0;j<7;j++) @(negedge clk);
        end
        if (decision_ready!==1 || ctu_done || frame_done) $fatal(1,"missing decision");
        decision_valid=1; accept_ctu=!retry;
        @(negedge clk);
        decision_valid=0;
        if (retry) begin
            if (ctu_done || frame_done) $fatal(1,"rejected data committed");
        end else begin
            while (!ctu_done) begin
                if (ref_valid || rec_ready || frame_done || frame_ready) $fatal(1,"early completion");
                @(negedge clk);
            end
            $display("CTU %0d %0d %0d %0d %0d %0d %0d %0d %0d",total,x,y,w,h,words,
                     tick-started,(!x && !y)?0:started-previous,waits-before_wait);
            previous=started;
            total++;
            @(negedge clk);
            if (ctu_done || frame_done!==(x+w==fw && y+h==fh)) $fatal(1,"frame boundary");
        end
    endtask
    initial begin
        stress=$test$plusargs("STRESS");
        fd=$fopen("vectors.vec","r");
        out_fd=$fopen("refs.out","w");
        if (!fd || !out_fd || $fscanf(fd,"%d",frames)!=1 || frames<=0) $fatal(1,"empty vectors");
        reset_dut();
        bad_packets();
        measuring=1;
        for (int f=0; f<frames; f++) begin
            if ($fscanf(fd,"%d %d",fw,fh)!=2) $fatal(1,"bad frame");
            start_frame(fw,fh);
            for (int ay=0; ay<fh; ay+=64) for (int ax=0; ax<fw; ax+=64) begin
                get_ctu(ax,ay);
                before_wait=waits;
                attempt=0;
                if (stress && (total%3==0 || (ax==64 && ay==64))) begin
                    run_ctu(1);
                    attempt=1;
                end
                run_ctu(0);
            end
            $display("FRAME %0d %0d",f,tick-first);
        end
        if ($fscanf(fd,"%d",fw)==1 || total==0 || total_refs!=259*(total+retries) ||
            (stress && (waits<512 || retries==0))) $fatal(1,"bad totals ctus=%0d refs=%0d rec=%0d retries=%0d waits=%0d",total,total_refs,total_rec,retries,waits);
        $fclose(out_fd);
        $display("PASS refs ctus=%0d refs=%0d rec=%0d retries=%0d waits=%0d",
                 total,total_refs,total_rec,retries,waits);
        $finish;
    end
endmodule
