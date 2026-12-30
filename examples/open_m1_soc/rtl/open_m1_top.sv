// Clean-room M1-Class Heterogeneous SoC Top-Level Integration
// Integrates: INT8 4x4 Systolic NPU + Tiled GPU Rasterizer + Q1.15 Audio FIR DSP + 4x4 Video DCT + MMIO Board I/O
// Packed ports ensure 100% compatibility with Yosys, OpenROAD, Verilator, Icarus, and Vivado.
module open_m1_top (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [3:0]  sw,
    input  logic [1:0]  accel_sel,     // 0=NPU, 1=GPU, 2=Audio, 3=Video
    input  logic        start_op,
    input  logic [63:0] data_in_flat,  // 4 x signed 16-bit lanes: lane i at [16*i +: 16]
    output logic [3:0]  led,
    output logic [31:0] result_bus,
    output logic        done_flag
);
    // 1. AI Neural Processor (4x4 INT8 Systolic MAC)
    logic [31:0]  npu_w_flat;
    logic [31:0]  npu_act_flat;
    /* verilator lint_off UNUSEDSIGNAL */
    logic [127:0] npu_acc_flat;
    /* verilator lint_on UNUSEDSIGNAL */
    assign npu_w_flat   = {data_in_flat[55:48], data_in_flat[39:32], data_in_flat[23:16], data_in_flat[7:0]};
    assign npu_act_flat = {data_in_flat[63:56], data_in_flat[47:40], data_in_flat[31:24], data_in_flat[15:8]};

    npu_systolic_4x4 u_npu (
        .clk(clk), .rst_n(rst_n), .clear_acc(sw[3]),
        .load_w(start_op && accel_sel == 2'd0 && sw[0]),
        .w_row(sw[2:1]), .w_in_flat(npu_w_flat),
        .en_mac(start_op && accel_sel == 2'd0 && !sw[0]),
        .act_in_flat(npu_act_flat), .acc_out_flat(npu_acc_flat)
    );

    // 2. Tiled GPU Edge-Function Rasterizer
    logic        gpu_valid, gpu_inside;
    logic [23:0] gpu_rgb;
    gpu_tile_shader u_gpu (
        .clk(clk), .rst_n(rst_n), .valid_in(start_op && accel_sel == 2'd1),
        .px($signed(data_in_flat[15:0])), .py($signed(data_in_flat[31:16])),
        .x0(16'sd0), .y0(16'sd0), .x1(16'sd16), .y1(16'sd0), .x2(16'sd0), .y2(16'sd16),
        .color_r(8'h33), .color_g(8'hAA), .color_b(8'hFF),
        .valid_out(gpu_valid), .inside_tri(gpu_inside), .pixel_rgb(gpu_rgb)
    );

    // 3. Audio 4-Tap Q1.15 FIR DSP (moving average 0.25 per tap = 8192)
    logic               aud_valid;
    logic signed [15:0] aud_out;
    audio_fir_dsp u_audio (
        .clk(clk), .rst_n(rst_n), .sample_valid(start_op && accel_sel == 2'd2),
        .sample_in($signed(data_in_flat[15:0])),
        .coeff_flat({16'sd8192, 16'sd8192, 16'sd8192, 16'sd8192}),
        .out_valid(aud_valid), .sample_out(aud_out)
    );

    // 4. Video 4-Point Integer DCT Encoder Core
    logic        vid_valid;
    /* verilator lint_off UNUSEDSIGNAL */
    logic [79:0] vid_out_flat;
    /* verilator lint_on UNUSEDSIGNAL */
    video_dct4x4 u_video (
        .clk(clk), .rst_n(rst_n), .valid_in(start_op && accel_sel == 2'd3),
        .row_in_flat(data_in_flat), .valid_out(vid_valid), .row_out_flat(vid_out_flat)
    );

    always_comb begin
        led = {vid_valid, aud_valid, gpu_inside, sw[0]};
        case (accel_sel)
            2'd0:    begin result_bus = npu_acc_flat[31:0]; done_flag = start_op; end
            2'd1:    begin result_bus = {8'd0, gpu_rgb}; done_flag = gpu_valid; end
            2'd2:    begin result_bus = {{16{aud_out[15]}}, aud_out}; done_flag = aud_valid; end
            default: begin result_bus = {{12{vid_out_flat[19]}}, vid_out_flat[19:0]}; done_flag = vid_valid; end
        endcase
    end
endmodule
