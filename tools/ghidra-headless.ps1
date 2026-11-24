# Runs Ghidra's headless analyzer with the project's JDK, without touching the system environment.
# Usage: powershell -File tools\ghidra-headless.ps1 <analyzeHeadless arguments...>
$ErrorActionPreference = 'Stop'
$ghidra = if ($env:K2_GHIDRA) { $env:K2_GHIDRA } else { 'D:\Tools\ghidra_12.2_PUBLIC' }
$jdk    = if ($env:K2_JDK)    { $env:K2_JDK }    else { 'D:\Tools\jdk\jdk-25.0.5.1+2' }
$env:JAVA_HOME = $jdk
$env:PATH = "$jdk\bin;$env:PATH"
& "$ghidra\support\analyzeHeadless.bat" @args
exit $LASTEXITCODE
