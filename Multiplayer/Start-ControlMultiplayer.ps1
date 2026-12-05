[CmdletBinding()]
param(
    [Parameter(Mandatory, Position = 0)]
    [ValidateSet('Host', 'Join')]
    [string] $Role,
    [Parameter(Mandatory, Position = 1)]
    [ipaddress] $Address,
    [string] $GameDirectory = 'D:\games\Control',
    [switch] $StartLevel
)

$ErrorActionPreference = 'Stop'
$directory = (Resolve-Path -LiteralPath $GameDirectory).ProviderPath
if ($StartLevel -and $Role -ne 'Host') {
    throw 'Only the host can start the level.'
}
if ($Address.AddressFamily -ne 'InterNetwork' -or
    $Address.GetAddressBytes()[0] -eq 0 -or $Address.GetAddressBytes()[0] -ge 224) {
    throw 'Supply the IPv4 address of the host PC.'
}
if ($Role -eq 'Host' -and !(Get-NetIPAddress -AddressFamily IPv4 -IPAddress $Address.IPAddressToString -ErrorAction SilentlyContinue)) {
    throw "$Address is not assigned to a network interface on this PC."
}
if ($Role -eq 'Host' -and (Get-NetUDPEndpoint -LocalPort 10000 -ErrorAction SilentlyContinue)) {
    throw 'UDP port 10000 is already in use on this PC.'
}

$hashes = @{
    'Control_DX11.exe'         = '4385797feadb0d2438d48c59dd60e1e56721e9dbd83f0133d73a795bc5393d96'
    'bonsai_rmdwin7_f.dll'     = '23205b7d223c1414950512d052dd0b9594ddd383a1724c35e5bb93c7ad8f973e'
    'coregame_rmdwin7_f.dll'   = '6ce70df41d3ba80395603be667295f44e6a2b21ee72287d34e731dc163f4c3f7'
    'network_rmdwin7_f.dll'    = '900d32efe0664d3a7e3fa9b2b0299b011ecb065a7ab294a5bf3ec9a8f77a6f0b'
    'platform_rmdwin7_f.dll'   = '8f6378c5aa6c01bfb50f976653bade30f3bc05e4c787257ada7abd4dd93900a1'
    'rl_rmdwin7_f.dll'         = '1d971b851f24702389ab529a44ecf508eb4aecb8bdbf4a42e3a13c926e498797'
    'ui_rmdwin7_f.dll'         = 'bb2deb2a0d320e84dc8ec454da45dac52edc9aa8fd8eb577c9bef6a37c42ee0a'
}
foreach ($file in $hashes.Keys) {
    if ((Get-FileHash -LiteralPath (Join-Path $directory $file) -Algorithm SHA256).Hash -ne $hashes[$file]) {
        throw "Unsupported build: $file differs from the investigated DX11 release."
    }
}
foreach ($file in 'xinput1_4.dll', 'plugins\ControlMultiplayer.dll') {
    if (!(Test-Path -LiteralPath (Join-Path $directory $file) -PathType Leaf)) {
        throw "Missing $file in $directory. Install the CSRM loader and the multiplayer plugin first."
    }
}

$launch = New-Object System.Diagnostics.ProcessStartInfo
$launch.FileName = Join-Path $directory 'Control_DX11.exe'
$launch.WorkingDirectory = $directory
$launch.UseShellExecute = $false
$launch.EnvironmentVariables.Remove('CSRM_LAN_HOST')
$launch.EnvironmentVariables.Remove('CSRM_LAN_JOIN')
$launch.EnvironmentVariables.Remove('CSRM_LAN_START_LEVEL')
if ($StartLevel) {
    $launch.EnvironmentVariables['CSRM_LAN_START_LEVEL'] = '1'
}
$launch.EnvironmentVariables["CSRM_LAN_$($Role.ToUpperInvariant())"] = $Address.IPAddressToString
[System.Diagnostics.Process]::Start($launch)
