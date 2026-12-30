// Clean-room educational 4-Tap Q1.15 Fixed-Point Audio FIR DSP Filter (I2S Stream)
// Uses packed coefficient bus for universal Yosys / Verilator / Vivado / OpenROAD synthesis.
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module audio_fir_dsp (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               sample_valid,
    input  logic signed [15:0] sample_in,
    input  logic [63:0]        coeff_flat, // 4 x Q1.15 taps: c0=[15:0]..c3=[63:48]
    output logic               out_valid,
    output logic signed [15:0] sample_out
);
    logic signed [15:0] c0, c1, c2, c3;
    logic signed [15:0] z1, z2, z3;
    /* verilator lint_off UNUSEDSIGNAL */
    logic signed [31:0] mac;
    /* verilator lint_on UNUSEDSIGNAL */

    always_comb begin
        c0 = $signed(coeff_flat[15:0]);
        c1 = $signed(coeff_flat[31:16]);
        c2 = $signed(coeff_flat[47:32]);
        c3 = $signed(coeff_flat[63:48]);
        mac = ($signed(sample_in) * c0)
            + ($signed(z1)        * c1)
            + ($signed(z2)        * c2)
            + ($signed(z3)        * c3);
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
