// Clean-room M1-Class Heterogeneous SoC Top-Level Integration
// Integrates: INT8 4x4 Systolic NPU + Tiled GPU Rasterizer + Q1.15 Audio FIR DSP + 4x4 Video DCT + MMIO Board I/O
module open_m1_top (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [3:0]  sw,
    input  logic [1:0]  accel_sel,     // 0=NPU, 1=GPU, 2=Audio, 3=Video
    input  logic        start_op,
    input  logic signed [15:0] data_in [0:3],
    output logic [3:0]  led,
    output logic [31:0] result_bus,
    output logic        done_flag
);
    // 1. AI Neural Processor (4x4 INT8 Systolic MAC)
    logic signed [7:0]  npu_w   [0:3];
    logic signed [7:0]  npu_act [0:3];
    logic signed [31:0] npu_acc [0:3];
    always_comb begin
        for (int i = 0; i < 4; i = i + 1) begin
            npu_w[i]   = data_in[i][7:0];
            npu_act[i] = data_in[i][15:8];
        end
    end
    npu_systolic_4x4 u_npu (
        .clk(clk), .rst_n(rst_n), .clear_acc(sw[3]),
        .load_w(start_op && accel_sel == 2'd0 && sw[0]),
        .w_row(sw[2:1]), .w_in(npu_w),
        .en_mac(start_op && accel_sel == 2'd0 && !sw[0]),
        .act_in(npu_act), .acc_out(npu_acc)
    );

    // 2. Tiled GPU Edge-Function Rasterizer
    logic        gpu_valid, gpu_inside;
    logic [23:0] gpu_rgb;
    gpu_tile_shader u_gpu (
        .clk(clk), .rst_n(rst_n), .valid_in(start_op && accel_sel == 2'd1),
        .px(data_in[0]), .py(data_in[1]),
        .x0(16'sd0), .y0(16'sd0), .x1(16'sd16), .y1(16'sd0), .x2(16'sd0), .y2(16'sd16),
        .color_r(8'h33), .color_g(8'hAA), .color_b(8'hFF),
        .valid_out(gpu_valid), .inside_tri(gpu_inside), .pixel_rgb(gpu_rgb)
    );

    // 3. Audio 4-Tap Q1.15 FIR DSP
    logic signed [15:0] aud_coeff [0:3];
    logic               aud_valid;
    logic signed [15:0] aud_out;
    always_comb begin
        aud_coeff[0] = 16'sd8192; aud_coeff[1] = 16'sd8192;
        aud_coeff[2] = 16'sd8192; aud_coeff[3] = 16'sd8192;
    end
    audio_fir_dsp u_audio (
        .clk(clk), .rst_n(rst_n), .sample_valid(start_op && accel_sel == 2'd2),
        .sample_in(data_in[0]), .coeff(aud_coeff),
        .out_valid(aud_valid), .sample_out(aud_out)
    );

    // 4. Video 4-Point Integer DCT Encoder Core
    logic               vid_valid;
    logic signed [19:0] vid_out [0:3];
    video_dct4x4 u_video (
        .clk(clk), .rst_n(rst_n), .valid_in(start_op && accel_sel == 2'd3),
        .row_in(data_in), .valid_out(vid_valid), .row_out(vid_out)
    );

    always_comb begin
        led = {vid_valid, aud_valid, gpu_inside, sw[0]};
        case (accel_sel)
            2'd0: begin result_bus = npu_acc[0]; done_flag = start_op; end
            2'd1: begin result_bus = {8'd0, gpu_rgb}; done_flag = gpu_valid; end
            2'd2: begin result_bus = {{16{aud_out[15]}}, aud_out}; done_flag = aud_valid; end
            default: begin result_bus = {{12{vid_out[0][19]}}, vid_out[0]}; done_flag = vid_valid; end
        endcase
    end
endmodule
