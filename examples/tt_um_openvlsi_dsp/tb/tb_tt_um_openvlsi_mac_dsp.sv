`timescale 1ns/1ps
`ifndef PERIOD
  `define PERIOD 20.0
`endif

module tb_tt_um_openvlsi_mac_dsp;
    reg  [7:0] ui_in  = 8'd0;
    wire [7:0] uo_out;
    reg  [7:0] uio_in = 8'd0;
    wire [7:0] uio_out;
    wire [7:0] uio_oe;
    reg        ena    = 1'b1;
    reg        clk    = 1'b0;
    reg        rst_n  = 1'b0;

    integer errors = 0;
    integer i;
    integer dac_ones = 0;

    tt_um_openvlsi_mac_dsp dut (
        .ui_in   (ui_in),
        .uo_out  (uo_out),
        .uio_in  (uio_in),
        .uio_out (uio_out),
        .uio_oe  (uio_oe),
        .ena     (ena),
        .clk     (clk),
        .rst_n   (rst_n)
    );

    always #(`PERIOD / 2.0) clk = ~clk;

    task automatic step_clk;
        begin
            @(posedge clk);
            #1;
        end
    endtask

    task automatic load_tap(input [1:0] addr, input signed [7:0] val);
        begin
            @(negedge clk);
            ui_in  = val;
            uio_in = {3'b000, 1'b0, 1'b0, addr, 1'b1};
            step_clk();
            @(negedge clk);
            uio_in = 8'd0;
        end
    endtask

    task automatic push_sample(input signed [7:0] s, input byp);
        begin
            @(negedge clk);
            ui_in  = s;
            uio_in = {3'b000, byp, 1'b1, 2'b00, 1'b0};
            step_clk();
            @(negedge clk);
            uio_in = 8'd0;
            if (!byp) repeat (4) step_clk();
        end
    endtask

    initial begin
        // 1. Reset check
        rst_n = 1'b0;
        ena   = 1'b1;
        repeat (3) step_clk();
        if (uio_oe !== 8'b1110_0000) begin
            $display("FAIL: uio_oe=%b expected 11100000", uio_oe);
            errors = errors + 1;
        end
        if (uo_out !== 8'd0) begin
            $display("FAIL: reset uo_out=%0d expected 0", $signed(uo_out));
            errors = errors + 1;
        end

        @(negedge clk);
        rst_n = 1'b1;
        step_clk();

        // 2. Default 4-tap moving average [+64, +64, +64, +64] step response (input = +80)
        // After 4 samples + 1 pipeline cycle: (4 * 80 * 64) >> 8 = 80
        repeat (4) push_sample(8'sd80, 1'b0);
        step_clk();
        if ($signed(uo_out) !== 8'sd80 || uio_out[6] !== 1'b0) begin
            $display("FAIL: moving-avg step uo_out=%0d sat=%b expected 80/0", $signed(uo_out), uio_out[6]);
            errors = errors + 1;
        end else begin
            $display("OK MA step: uo_out=%0d sat=%b", $signed(uo_out), uio_out[6]);
        end

        // 3. Program saturating gain taps [+127, +127, +127, +127] and verify positive saturation (+127, sat=1)
        load_tap(2'd0, 8'sd127);
        load_tap(2'd1, 8'sd127);
        load_tap(2'd2, 8'sd127);
        load_tap(2'd3, 8'sd127);
        repeat (4) push_sample(8'sd100, 1'b0);
        step_clk();
        if ($signed(uo_out) !== 8'sd127 || uio_out[6] !== 1'b1) begin
            $display("FAIL: saturation uo_out=%0d sat=%b expected 127/1", $signed(uo_out), uio_out[6]);
            errors = errors + 1;
        end else begin
            $display("OK saturation: uo_out=%0d sat=%b", $signed(uo_out), uio_out[6]);
        end

        // 4. Bypass mode check (input = -42 -> uo_out = -42, sat = 0)
        push_sample(-8'sd42, 1'b1);
        step_clk();
        if ($signed(uo_out) !== -8'sd42 || uio_out[6] !== 1'b0) begin
            $display("FAIL: bypass uo_out=%0d sat=%b expected -42/0", $signed(uo_out), uio_out[6]);
            errors = errors + 1;
        end else begin
            $display("OK bypass: uo_out=%0d sat=%b", $signed(uo_out), uio_out[6]);
        end

        // 5. Sigma-delta PDM DAC duty cycle check at y_out = +64 (offset binary = 192 -> ~75% ones)
        push_sample(8'sd64, 1'b1);
        step_clk();
        dac_ones = 0;
        for (i = 0; i < 64; i = i + 1) begin
            step_clk();
            if (uio_out[5] === 1'b1) dac_ones = dac_ones + 1;
        end
        if (dac_ones < 44 || dac_ones > 52) begin
            $display("FAIL: PDM DAC ones=%0d/64 expected ~48", dac_ones);
            errors = errors + 1;
        end else begin
            $display("OK PDM DAC: %0d/64 ones (~75%% duty)", dac_ones);
        end

        if (errors == 0)
            $display("PASS: all 5 tt_um_openvlsi_mac_dsp checks passed!");
        else
            $display("FAIL: %0d error(s)", errors);
        $finish;
    end
endmodule
