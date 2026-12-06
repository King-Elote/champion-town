`timescale 1ns/1ps
// Renders one frame in each mode and writes what the HDMI pins carried to
// PPM files (640x480), and decodes the I2C writes to the ADV7513.
module tb_video_engine;
    reg clk = 0, reset = 1;
    always #10 clk = ~clk;              // 50 MHz

    reg  [16:0] addr = 0; reg wr = 0, rd = 0; reg [31:0] wdata = 0;
    wire [31:0] rdata;
    wire [23:0] d; wire de, hs, vs, pclk;
    wire scl, sda;
    pullup(scl); pullup(sda);

    video_engine dut (.clk(clk), .reset(reset), .avs_address(addr), .avs_write(wr),
        .avs_writedata(wdata), .avs_read(rd), .avs_readdata(rdata),
        .hdmi_d(d), .hdmi_de(de), .hdmi_hs(hs), .hdmi_vs(vs), .hdmi_clk(pclk),
        .hdmi_scl(scl), .hdmi_sda(sda), .hdmi_int(1'b1));

    task w(input [31:0] byte_addr, input [31:0] v);
        begin
            @(negedge clk); addr = byte_addr[18:2]; wdata = v; wr = 1;
            @(negedge clk); wr = 0;
        end
    endtask
    task r(input [31:0] byte_addr, output [31:0] v);
        begin
            @(negedge clk); addr = byte_addr[18:2]; rd = 1;
            @(negedge clk); rd = 0; v = rdata;
        end
    endtask

    // ---------------- capture one frame from the HDMI pins (rising pclk)
    integer fd, x, y, nde, hs_low, frames_seen;
    reg [23:0] img [0:640*480-1];
    reg capturing;
    integer cx, cy;
    reg prev_de, prev_vs;
    initial begin capturing = 0; cx = 0; cy = 0; prev_de = 0; prev_vs = 1; end
    always @(posedge pclk) begin
        if (capturing) begin
            if (de) begin
                if (cx < 640 && cy < 480) img[cy*640+cx] = d;
                cx = cx + 1;
            end
            if (prev_de && !de) begin cx = 0; cy = cy + 1; end
        end
        prev_de = de;
    end

    task grab_frame(input [8*32-1:0] name);
        integer i;
        begin
            // wait for the start of a frame (vsync pulse end)
            @(negedge vs); @(posedge vs);
            cx = 0; cy = 0; capturing = 1;
            @(negedge vs);
            capturing = 0;
            $display("captured %0d lines into %0s; samples %h %h %h %h", cy, name, img[0], img[10*640+40], img[200*640+200], img[420*640+30]);
            fd = $fopen(name, "wb");
            $fwrite(fd, "P6\n640 480\n255\n");
            for (i = 0; i < 640*480; i = i + 1)
                $fwrite(fd, "%c%c%c", img[i][23:16], img[i][15:8], img[i][7:0]);
            $fclose(fd);
        end
    endtask

    integer k;
    always @(posedge clk) if (dut.mode && dut.rs == 3'd6 && dut.rl == 8'd50) begin
        $write("lb line50:"); for (k = 20; k < 32; k = k + 1) $write(" %h", dut.lb_ram[k]); $write("\n");
    end
    always @(posedge clk) if (dut.mode && dut.rs == 3'd2 && dut.sidx == 0 && dut.rl == 8'd50) begin
        $write("after BG line50:"); for (k = 20; k < 32; k = k + 1) $write(" %h", dut.lb_ram[k]); $write("\n");
    end
    always @(posedge clk) if (dut.mode && dut.rs == 3'd1 && dut.rl == 8'd50 && dut.p2_v && dut.p2_x >= 20 && dut.p2_x < 25)
        $display("x=%0d tile_ra=%h tile_q=%h tb=%0d map_q=%h", dut.p2_x, dut.tile_ra, dut.tile_q, dut.p2_tb, dut.map_q);
    initial begin #2000000; $display("tile0 %h %h %h %h", dut.tile_ram[0], dut.tile_ram[1], dut.tile_ram[2], dut.tile_ram[3]); end
    // ---------------- I2C decoder
    reg [7:0] ib; integer ibits, ibytes; reg prev_sda;
    initial begin ibits = 0; ibytes = 0; prev_sda = 1; end
    always @(sda) if (scl === 1'b1 || scl === 1'bz) begin
        if (prev_sda && !sda) begin ibits = 0; ibytes = 0; end
        if (!prev_sda && sda && ibytes > 0 && ibytes < 60) $write(" P\n");
        prev_sda = sda;
    end
    integer i2c_lines = 0;
    always @(posedge scl) begin
        if (ibits < 8) ib = {ib[6:0], (sda === 1'b0) ? 1'b0 : 1'b1};
        ibits = ibits + 1;
        if (ibits == 9) begin
            if (i2c_lines < 16) $write(" %02x", ib);
            ibits = 0; ibytes = ibytes + 1;
            if (ibytes == 3) i2c_lines = i2c_lines + 1;
        end
    end

    // ---------------- stimulus
    integer t, px, py, i;
    reg [31:0] v;
    reg [7:0] c0, c1, c2, c3;
    function automatic [7:0] tile_pix(input integer tile, input integer qx, input integer qy);
        begin
            case (tile)
                0: tile_pix = 8'h34;
                1: tile_pix = ((qx ^ qy) & 4) ? 8'hD6 : 8'hB1;         // path checker
                2: tile_pix = (qx == 0 || qy == 0) ? 8'hFF : 8'h0B;    // water w/ grid
                default: tile_pix = (qx + qy) & 8'hFF;
            endcase
        end
    endfunction
    function automatic [7:0] spr_pix(input integer qx, input integer qy);
        begin
            if ((qx-8)*(qx-8) + (qy-8)*(qy-8) < 36) spr_pix = 8'hE0;   // red ball
            else if (qx < 2) spr_pix = 8'hFC;                           // yellow bar
            else spr_pix = 8'hE3;                                       // transparent
        end
    endfunction

    initial begin
        repeat (5) @(posedge clk);
        reset = 0;
        r(32'h36020, v); $display("ID = %08x (expect 54494c45)", v);

        // tiles 0..3
        for (t = 0; t < 4; t = t + 1)
            for (py = 0; py < 16; py = py + 1)
                for (px = 0; px < 16; px = px + 4)
                begin
                    c0 = tile_pix(t,px+0,py); c1 = tile_pix(t,px+1,py); c2 = tile_pix(t,px+2,py); c3 = tile_pix(t,px+3,py);
                    w(32'h20000 + t*256 + py*16 + px, {c3, c2, c1, c0});
                end
        // map: border of water, path cross, grass elsewhere, 64x64
        for (py = 0; py < 64; py = py + 1)
            for (px = 0; px < 64; px = px + 4) begin
                c0 = (py == 0 || px == 0) ? 2 : (py == 7) ? 1 : (px == 8) ? 1 : 0;
                c1 = (py == 0) ? 2 : (py == 7 || px+1 == 8) ? 1 : 0;
                c2 = (py == 0) ? 2 : (py == 7 || px+2 == 8) ? 1 : 0;
                c3 = (py == 0) ? 2 : (py == 7 || px+3 == 8) ? 3 : 0;
                w(32'h34000 + py*64 + px, {c3, c2, c1, c0});
            end
        // sprite pattern 0
        for (py = 0; py < 16; py = py + 1)
            for (px = 0; px < 16; px = px + 4)
                begin
                    c0 = spr_pix(px+0,py); c1 = spr_pix(px+1,py); c2 = spr_pix(px+2,py); c3 = spr_pix(px+3,py);
                    w(32'h30000 + py*16 + px, {c3, c2, c1, c0});
                end
        // sprites: one at (100,100), one flipped and clipped at (-6, 50), one at (310,230)
        w(32'h35000, {1'b1, 4'd0, 1'b0, 6'd0, 10'd100, 10'd100});
        w(32'h35004, {1'b1, 4'd0, 1'b1, 6'd0, 10'd50, 10'h3FA});
        w(32'h35008, {1'b1, 4'd0, 1'b0, 6'd0, 10'd230, 10'd310});
        // overlay: all key, except a white HUD box at (10..59, 200..219)
        for (i = 0; i < 19200; i = i + 1) begin
            py = (i * 4) / 320; px = (i * 4) % 320;
            w(i * 4, (py >= 200 && py < 220 && px >= 8 && px < 60) ? 32'hFFFFFFFF : 32'hE3E3E3E3);
        end
        w(32'h36004, 5);          // scroll x
        w(32'h36008, 3);          // scroll y
        w(32'h36000, 1);          // FPGA mode
        grab_frame("frame_fpga.ppm");
        r(32'h36018, v); $display("last line render cycles = %0d", v);
        r(32'h3601C, v); $display("worst line render cycles = %0d (budget 3200)", v);
        r(32'h36024, v); $display("sprite-line hits last frame = %0d", v);
        r(32'h36010, v); $display("frame counter = %0d", v);

        // ARM mode: show the framebuffer as-is (diagonal ramp written by "ARM")
        for (i = 0; i < 19200; i = i + 1) begin
            py = (i * 4) / 320; px = (i * 4) % 320;
            w(i * 4, {px[7:0]+8'd3 ^ py[7:0], px[7:0]+8'd2 ^ py[7:0], px[7:0]+8'd1 ^ py[7:0], px[7:0] ^ py[7:0]});
        end
        w(32'h36000, 0);
        grab_frame("frame_arm.ppm");
        r(32'h3601C, v); $display("ARM mode worst line cycles = %0d", v);
        $finish;
    end
endmodule
