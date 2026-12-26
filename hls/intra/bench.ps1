$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/work/solution/syn/verilog"
try {
    Get-ChildItem -Filter hevc_intra*.v -Name | Set-Content files.f -Encoding ascii
    xvlog -f files.f
    if ($LASTEXITCODE) { throw 'Verilog compilation failed' }
    xvlog -sv "$PSScriptRoot/bench.sv"
    if ($LASTEXITCODE) { throw 'Benchmark compilation failed' }
    xelab bench -s test
    if ($LASTEXITCODE) { throw 'Elaboration failed' }
    xsim test -runall -log bench.log
    if ($LASTEXITCODE -or !(Select-String 'BENCH PASS' bench.log -Quiet)) { throw 'RTL benchmark failed' }
} finally {
    Pop-Location
}
