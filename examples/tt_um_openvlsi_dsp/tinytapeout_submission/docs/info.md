## How it works

Four signed 8-bit filter taps reset to [+64,+64,+64,+64] (moving average) and update at runtime via uio_in[0]=cfg_we and uio_in[2:1]=tap_addr. A folded 4-cycle signed 8x8 MAC computes (sum(x[k]*coeff[k]) >>> 8) with signed saturation to [-128,+127] on uo_out while a continuous 1st-order sigma-delta modulator drives a 1-bit PDM DAC on uio_out[5].

## How to test

Assert rst_n=0 for 3 cycles, release rst_n=1, drive signed samples on ui_in with uio_in[3]=1 (sample_valid) and wait 4 cycles per sample. Verify moving-average output on uo_out, program taps via uio_in[0]=1, test bypass on uio_in[4]=1, and measure average PDM duty cycle on uio_out[5].

## External hardware

Optional RC low-pass filter on uio_out[5] to observe analog PDM DAC output.
