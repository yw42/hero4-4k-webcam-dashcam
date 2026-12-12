$ErrorActionPreference = 'Stop'
$RepoRoot = Split-Path -Parent $PSScriptRoot
Set-Location $RepoRoot

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$bootLog = "build\logs\windows-recovery-boot-$stamp.log"

$dev = Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like 'USB\VID_4255&PID_0009*' }
if (-not $dev) {
    throw 'HERO4 4255:0009 not found!'
}
$dev | Format-List Status, FriendlyName, InstanceId | Out-String | Write-Output

$cmdline = 'mem=500M@0x00500000 root=/dev/ram0 init=/init console=tty0 mtdparts=ambarella_nand:507008k(firmware_raw),-(calibration_data)ro '
$initrd = 'build\win-recovery-bootstrap\initrd-h4-recovery-audited.lzma'
$initrdSha = '9d3695ff319482dafad67ffe6cad1d137cc70385465440ae80b1a88a75c67c3c'

Write-Output '=== Phase 1: Booting audited recovery RAM Linux ==='
& .\.venv-win\Scripts\python.exe scripts\gpboot_h4_windows.py `
    --custom-ram `
    --initrd $initrd `
    --initrd-sha256 $initrdSha `
    --cmdline $cmdline 2>&1 | Tee-Object -FilePath $bootLog

if ($LASTEXITCODE -ne 0) {
    throw "gpboot_h4_windows.py failed with exit code $LASTEXITCODE"
}

Write-Output '=== Phase 2: Waiting for RNDIS USB Ethernet adapter ==='
$nic = $null
for ($i = 0; $i -lt 45; $i++) {
    $nic = Get-NetAdapter | Where-Object { $_.InterfaceDescription -like '*USB Ethernet/RNDIS Gadget*' -and $_.Status -eq 'Up' } | Select-Object -First 1
    if ($nic) { break }
    Start-Sleep -Seconds 1
}
if (-not $nic) {
    Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match 'VID_0525|VID_4255' } | Format-List | Out-String | Write-Output
    throw 'RNDIS adapter did not come up within 45s'
}
$nic | Format-List Name, InterfaceDescription, Status, ifIndex, MacAddress | Out-String | Write-Output

$idx = $nic.ifIndex
Get-NetIPAddress -InterfaceIndex $idx -AddressFamily IPv4 -ErrorAction SilentlyContinue | Remove-NetIPAddress -Confirm:$false -ErrorAction SilentlyContinue
New-NetIPAddress -InterfaceIndex $idx -IPAddress 10.9.9.2 -PrefixLength 24 -ErrorAction Stop | Out-Null

# Wait until IP address reaches Preferred state and 10.9.9.1 responds
for ($i = 0; $i -lt 20; $i++) {
    $ip = Get-NetIPAddress -InterfaceIndex $idx -AddressFamily IPv4 -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($ip -and $ip.AddressState -eq 'Preferred') {
        if (Test-Connection -ComputerName 10.9.9.1 -Count 1 -Quiet) {
            Write-Output 'RNDIS 10.9.9.1 reachable!'
            break
        }
    }
    Start-Sleep -Seconds 1
}

Write-Output '=== Phase 3: Running audited calibration backup + upload + flash + readback SHA256 ==='
& .\.venv-win\Scripts\python.exe scripts\run_audited_recovery_windows.py
if ($LASTEXITCODE -ne 0) {
    throw "run_audited_recovery_windows.py failed with exit code $LASTEXITCODE"
}
Write-Output '=== ALL_RECOVERY_PHASES_SUCCEEDED ==='
