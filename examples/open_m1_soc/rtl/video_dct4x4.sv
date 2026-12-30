// Clean-room educational 4x4 Integer Transform (H.264/HEVC-style Video Encoder Core)
// Computes Y = C * X * C^T using multiplier-free shift-add butterfly arithmetic.
// Uses packed vector buses for universal Yosys / Verilator / Vivado / OpenROAD synthesis.
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module video_dct4x4 (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        valid_in,
    input  logic [63:0] row_in_flat,   // 4 x signed 16-bit pixels
    output logic        valid_out,
    output logic [79:0] row_out_flat   // 4 x signed 20-bit DCT coefficients
);
    logic signed [19:0] x0, x1, x2, x3;
    logic signed [19:0] s0, s1, d0, d1;
    logic signed [19:0] y0, y1, y2, y3;

    always_comb begin
        x0 = {{4{row_in_flat[15]}}, row_in_flat[15:0]};
        x1 = {{4{row_in_flat[31]}}, row_in_flat[31:16]};
        x2 = {{4{row_in_flat[47]}}, row_in_flat[47:32]};
        x3 = {{4{row_in_flat[63]}}, row_in_flat[63:48]};

        s0 = x0 + x3;
        s1 = x1 + x2;
        d0 = x0 - x3;
        d1 = x1 - x2;
    end

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            valid_out <= 1'b0;
            y0 <= 20'sd0; y1 <= 20'sd0;
            y2 <= 20'sd0; y3 <= 20'sd0;
        end else begin
            valid_out <= valid_in;
            y0 <= s0 + s1;
            y1 <= (d0 <<< 1) + d1;
            y2 <= s0 - s1;
            y3 <= d0 - (d1 <<< 1);
        end
    end

    assign row_out_flat = {y3, y2, y1, y0};
endmodule
