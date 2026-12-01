`timescale 1ns/1ps
module tb_motorsentinel_bringup;
    logic PCLK = 0;
    always #10 PCLK = ~PCLK;
    logic PRESETn = 0, PSEL = 0, PENABLE = 0, PWRITE = 0;
    logic [31:0] PADDR = 0, PWDATA = 0;
    wire [31:0] PRDATA;
    wire PREADY, PSLVERR;
    integer checks = 0;
    integer i;
    logic [31:0] before_cycles;
    motorsentinel_bringup_apb dut (.*);

    task automatic check(input bit condition, input string message);
        checks++;
        if (!condition) $fatal(1, "FAIL: %s", message);
    endtask

    task automatic read_check(input logic [31:0] addr, expected);
        @(negedge PCLK);
        PADDR = addr; PSEL = 1; PENABLE = 0; PWRITE = 0;
        @(negedge PCLK); PENABLE = 1;
        #1;
        check(PREADY && !PSLVERR, "zero-wait APB response");
        check(PRDATA === expected, $sformatf("read %h expected %h got %h", addr, expected, PRDATA));
        @(negedge PCLK); PSEL = 0; PENABLE = 0;
    endtask

    task automatic write_word(input logic [31:0] addr, value);
        @(negedge PCLK);
        PADDR = addr; PWDATA = value; PSEL = 1; PENABLE = 0; PWRITE = 1;
        @(negedge PCLK); PENABLE = 1;
        @(negedge PCLK); PSEL = 0; PENABLE = 0; PWRITE = 0;
    endtask

    initial begin
        #1; PRESETn = 1;
        #1; PRESETn = 0;
        #1; check(dut.scratch_q === 0 && dut.writes_q === 0 && dut.cycles_q === 0,
                  "asynchronous reset clears all writable state");
        @(negedge PCLK); PRESETn = 1;
        read_check(32'h40000600, 32'h4d53b001);
        read_check(32'h40000604, 0);
        read_check(32'h4000060c, 0);
        for (i = 0; i < 32; i++) begin
            write_word(32'h40000604, 32'b1 << i);
            read_check(32'h40000604, 32'b1 << i);
            write_word(32'h40000604, ~(32'b1 << i));
            read_check(32'h40000604, ~(32'b1 << i));
        end
        read_check(32'h4000060c, 64);
        // Setup phase and an unselected access must not write.
        @(negedge PCLK);
        PSEL = 1; PENABLE = 0; PWRITE = 1; PADDR = 32'h40000604; PWDATA = 0;
        repeat (3) @(negedge PCLK);
        PSEL = 0; PENABLE = 1;
        repeat (3) @(negedge PCLK);
        PWRITE = 0; PENABLE = 0;
        read_check(32'h40000604, 32'h7fffffff);
        read_check(32'h4000060c, 64);
        write_word(32'h40000600, 0);
        write_word(32'h40000608, 0);
        write_word(32'h4000060c, 0);
        write_word(32'h40000605, 0);
        write_word(32'h400006fc, 0);
        read_check(32'h40000600, 32'h4d53b001);
        read_check(32'h40000604, 32'h7fffffff);
        read_check(32'h4000060c, 64);
        read_check(32'h400006fc, 0);
        @(negedge PCLK); PADDR = 32'h40000608;
        #1; before_cycles = PRDATA;
        repeat (10) @(negedge PCLK);
        #1; check(PRDATA - before_cycles == 10, "clock counter increments once per PCLK");
        #2; PRESETn = 0;
        #1; check(dut.scratch_q === 0 && dut.writes_q === 0 && dut.cycles_q === 0,
                  "reset during operation clears the register state");
        @(negedge PCLK); PRESETn = 1;
        read_check(32'h40000604, 0);
        read_check(32'h4000060c, 0);
        $display("PASS: APB bring-up peripheral, %0d checks", checks);
        $finish;
    end
    initial begin
        #100000; $fatal(1, "bring-up test timed out");
    end
endmodule
