logic [31:0] random_state;
int cycle = 0;
int seed = 1;

initial begin
    if ($value$plusargs("SEED=%d", seed)) begin end
    random_state = seed == 0 ? 1 : 32'(seed);
end

always @(negedge clk) begin
    random_state = random_state ^ (random_state << 13);
    random_state = random_state ^ (random_state >> 17);
    random_state = random_state ^ (random_state << 5);
    cycle = cycle + 1;
end

wire ready_pattern = seed == 0 || (cycle % 211 > 37 && random_state[1:0] != 0);
