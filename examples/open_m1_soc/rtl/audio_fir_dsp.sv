// Clean-room educational 4-Tap Q1.15 Fixed-Point Audio FIR DSP Filter (I2S Stream)
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module audio_fir_dsp (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               sample_valid,
    input  logic signed [15:0] sample_in,
    input  logic signed [15:0] coeff [0:3],
    output logic               out_valid,
    output logic signed [15:0] sample_out
);
    logic signed [15:0] z1, z2, z3;
    /* verilator lint_off UNUSEDSIGNAL */
    logic signed [31:0] mac;
    /* verilator lint_on UNUSEDSIGNAL */

    always_comb begin
        mac = ($signed(sample_in) * $signed(coeff[0]))
            + ($signed(z1)        * $signed(coeff[1]))
            + ($signed(z2)        * $signed(coeff[2]))
            + ($signed(z3)        * $signed(coeff[3]));
    end

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            z1 <= 16'sd0; z2 <= 16'sd0; z3 <= 16'sd0;
            out_valid  <= 1'b0;
            sample_out <= 16'sd0;
        end else begin
            out_valid <= sample_valid;
            if (sample_valid) begin
                // Q1.15 shift-right by 15
                sample_out <= mac[30:15];
                z3 <= z2;
                z2 <= z1;
                z1 <= sample_in;
            end
        end
    end
endmodule
