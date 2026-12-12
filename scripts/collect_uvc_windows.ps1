# Collect HERO4 USB webcam evidence on a Windows host.
#
# ASCII only on purpose: this file may travel through a FAT32 card or a zip
# archive, and non-ASCII text in a .ps1 gets mangled on the way. Keep it that
# way when editing.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File collect_uvc_windows.ps1
#   powershell -ExecutionPolicy Bypass -File collect_uvc_windows.ps1 -Out my-run
#   powershell -ExecutionPolicy Bypass -File collect_uvc_windows.ps1 -Device "GoPro Webcam" -Seconds 60
#
# -Device takes the DirectShow video device name as printed by
# `ffmpeg -f dshow -list_devices true -i ""`. When given and ffmpeg is on PATH,
# the script also captures a clip and probes it. Capture is optional: the
# enumeration evidence below is what matters first.
#
# Writes report-<timestamp>/ plus report-<timestamp>.zip. Send the zip back.

param(
    [string]$Out = ("report-" + (Get-Date -Format "yyyyMMdd-HHmmss")),
    [string]$Device = "",
    [int]$Seconds = 60
)

$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Path $Out -Force | Out-Null

function Save-Text {
    param([string]$Name, [string]$Text)
    $path = Join-Path $Out $Name
    [System.IO.File]::WriteAllText($path, $Text, (New-Object System.Text.UTF8Encoding($false)))
}

function Try-Collect {
    param([string]$Name, [scriptblock]$Block)
    try {
        $text = (& $Block 2>&1 | Out-String -Width 4096)
        Save-Text $Name $text
    } catch {
        Save-Text $Name ("ERROR: " + $_.Exception.Message + "`r`n")
    }
}

Try-Collect '01-system.txt' {
    '== OS =='
    Get-CimInstance Win32_OperatingSystem |
        Format-List Caption, Version, BuildNumber, OSArchitecture | Out-String
    '== Computer =='
    Get-CimInstance Win32_ComputerSystem |
        Format-List Manufacturer, Model | Out-String
    '== PowerShell =='
    $PSVersionTable | Out-String
    '== Time =='
    (Get-Date).ToString('o')
}

Try-Collect '02-camera-devices.txt' {
    '== PnP: Camera / Media / Image classes =='
    Get-PnpDevice -Class Camera, Media, Image -ErrorAction SilentlyContinue |
        Select-Object Status, Class, FriendlyName, InstanceId, ProblemDescription |
        Format-Table -AutoSize | Out-String -Width 4096

    '== Any device whose instance id mentions VID_1D6B (expected) or VID_2672 (stock StillImage) =='
    Get-PnpDevice -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -match 'VID_1D6B|VID_2672' } |
        Select-Object Status, Class, FriendlyName, InstanceId |
        Format-Table -AutoSize | Out-String -Width 4096
}

Try-Collect '03-device-properties.txt' {
    $ids = Get-PnpDevice -ErrorAction SilentlyContinue |
        Where-Object { $_.InstanceId -match 'VID_1D6B|VID_2672' } |
        Select-Object -ExpandProperty InstanceId

    if (-not $ids) {
        'no device with VID_1D6B or VID_2672 present'
        'expected after the webcam service starts: 1D6B:0104'
        'stock firmware shows: 2672:000E (GoPro StillImage)'
    }

    $keys = @(
        'DEVPKEY_Device_HardwareIds',
        'DEVPKEY_Device_DeviceDesc',
        'DEVPKEY_Device_Manufacturer',
        'DEVPKEY_Device_DriverVersion',
        'DEVPKEY_Device_BusReportedDeviceDesc'
    )

    foreach ($id in $ids) {
        "== $id =="
        foreach ($k in $keys) {
            $p = Get-PnpDeviceProperty -InstanceId $id -KeyName $k -ErrorAction SilentlyContinue
            if ($p) { '{0} = {1}' -f $k, ($p.Data -join ', ') }
        }
    }
}

Try-Collect '04-pnputil.txt' {
    '== pnputil /enum-devices /class Camera =='
    pnputil /enum-devices /class Camera 2>&1 | Out-String

    '== pnputil /enum-devices /connected, filtered =='
    $all = pnputil /enum-devices /connected 2>&1 | Out-String
    ($all -split "`r?`n" | Where-Object { $_ -match 'GoPro|Camera|1D6B|2672' }) -join "`r`n"
}

Try-Collect '05-registry-usb.txt' {
    'Only instance keys are listed; full descriptors are not exposed here.'
    Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Enum\USB' -ErrorAction SilentlyContinue |
        Where-Object { $_.PSChildName -match 'VID_1D6B|VID_2672' } |
        ForEach-Object {
            "== $($_.PSChildName) =="
            Get-ItemProperty $_.PSPath | Out-String
        }
}

Try-Collect '06-events.txt' {
    'Last 30 minutes of System log entries mentioning USB or camera:'
    Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = (Get-Date).AddMinutes(-30) } -MaxEvents 300 -ErrorAction SilentlyContinue |
        Where-Object { $_.Message -match 'USB|camera|uvc' } |
        Select-Object TimeCreated, Id, ProviderName, Message |
        Format-List | Out-String -Width 4096
}

Try-Collect '07-ffmpeg.txt' {
    $ff = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if (-not $ff) {
        'ffmpeg not found in PATH; skip DirectShow enumeration.'
        'For formats without ffmpeg, use OBS: Sources -> Video Capture Device -> Properties,'
        'and record the resolution / frame rate / video format lists it offers.'
    } else {
        '== ffmpeg version =='
        (& $ff.Source -hide_banner -version 2>&1 | Select-Object -First 3) -join "`r`n"

        '== DirectShow video devices =='
        (& $ff.Source -hide_banner -f dshow -list_devices true -i '' 2>&1) -join "`r`n"

        if ($Device) {
            "== formats offered by '$Device' =="
            (& $ff.Source -hide_banner -f dshow -list_options true -i "video=$Device" 2>&1) -join "`r`n"
        } else {
            'Pass -Device "<name>" to also list formats and capture a clip.'
        }
    }
}

if ($Device) {
    $cap = Join-Path $Out '40-capture.mp4'
    $log = Join-Path $Out '40-capture.log'
    try {
        & ffmpeg -hide_banner -y -f dshow -i "video=$Device" -t $Seconds -an $cap *> $log
        if (Test-Path $cap) {
            $probe = Get-Command ffprobe -ErrorAction SilentlyContinue
            if ($probe) {
                $out = & $probe.Source -hide_banner -v error -select_streams v:0 `
                    -show_entries stream=codec_name,profile,width,height,r_frame_rate,avg_frame_rate `
                    -show_entries format=duration,bit_rate -of default=noprint_wrappers=1 $cap 2>&1
                Save-Text '50-probe.txt' (($out | Out-String) + "`r`nfile: $cap")
            }
        } else {
            Save-Text '40-capture-error.txt' "capture produced no file; see 40-capture.log"
        }
    } catch {
        Save-Text '40-capture-error.txt' $_.Exception.Message
    }
}

Save-Text '00-summary.txt' @"
HERO4 USB webcam - Windows host evidence
output directory : $Out
directshow device: $(if ($Device) { $Device } else { '(not given, capture skipped)' })
capture seconds  : $Seconds

Send the whole $Out.zip back. Nothing in this folder needs to be filtered by hand.

What the reader looks for:
  1. Does any PnP device expose VID_1D6B and PID_0104 (02/03/04/05)?
  2. If OBS is the target, what formats does it offer (07-ffmpeg.txt or OBS screenshots)?
  3. Does a capture decode, and at what frame rate (50-probe.txt)?
"@

$zip = "$Out.zip"
try {
    Compress-Archive -Path $Out -DestinationPath $zip -Force
    Write-Host "wrote $zip"
} catch {
    Write-Host ("zip failed: " + $_.Exception.Message)
    Write-Host "compress the $Out folder by hand and send that"
}
Write-Host "summary: $(Join-Path $Out '00-summary.txt')"
