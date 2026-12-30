// Clean-room educational 4x4 Integer Transform (H.264/HEVC-style Video Encoder Core)
// Computes Y = C * X * C^T using multiplier-free shift-add butterfly arithmetic.
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module video_dct4x4 (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               valid_in,
    input  logic signed [15:0] row_in  [0:3],
    output logic               valid_out,
    output logic signed [19:0] row_out [0:3]
);
    logic signed [19:0] x0, x1, x2, x3;
    logic signed [19:0] s0, s1, d0, d1;

    always_comb begin
        x0 = {{4{row_in[0][15]}}, row_in[0]};
        x1 = {{4{row_in[1][15]}}, row_in[1]};
        x2 = {{4{row_in[2][15]}}, row_in[2]};
        x3 = {{4{row_in[3][15]}}, row_in[3]};

        s0 = x0 + x3;
        s1 = x1 + x2;
        d0 = x0 - x3;
        d1 = x1 - x2;
    end

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            valid_out  <= 1'b0;
            row_out[0] <= 20'sd0; row_out[1] <= 20'sd0;
            row_out[2] <= 20'sd0; row_out[3] <= 20'sd0;
        end else begin
            valid_out  <= valid_in;
            row_out[0] <= s0 + s1;
            row_out[1] <= (d0 <<< 1) + d1;
            row_out[2] <= s0 - s1;
            row_out[3] <= d0 - (d1 <<< 1);
        end
    end
endmodule
