# Wait for the active full -Probe run. Do not restart or stop the game.
param([ValidateRange(1,600)][int]$TimeoutSeconds=300)
$ErrorActionPreference='Stop'
Set-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
$lab=(Resolve-Path -LiteralPath 'build\sandbox').ProviderPath
if ($lab -ne 'D:\dev\salf_ext\build\sandbox'){throw 'Unexpected lab'}
$exe=Join-Path $lab 'SALF-STORIES.exe'
$proc=Get-Process -Name SALF-STORIES -ErrorAction SilentlyContinue | Where-Object Path -eq $exe
if (!$proc){throw 'Start the full regression with .\run.ps1 -Probe first'}
$deadline=(Get-Date).AddSeconds($TimeoutSeconds)
while ((Get-Date) -lt $deadline){
    if($proc.HasExited){throw 'The lab exited before completing the test'}
    $hostFile=Join-Path $lab 'host.log'
    $runtime='build\runtime.log'
    $marker="HOST attaching pid=$($proc.Id) "
    # The host appends while this is read. PowerShell can emit multiple raw
    # chunks for a growing file. Search one contiguous string for this PID.
    $session=(Get-Content -LiteralPath $hostFile -Raw) -join ''
    $from=$session.LastIndexOf($marker)
    if($from -ge 0){
        $current=$session.Substring($from)
        if($current -match 'HOST FAIL |FAULT ip='){throw 'Engine failure. Inspect build\sandbox\host.log'}
        if($current -match 'HOST installed' -and $current -notmatch 'PROBE game frames'){
            throw 'This session does not have the regression probe enabled'
        }
        if($current -match 'PACK VCSBOOT marker=VCS4 ok' -and (Test-Path -LiteralPath $runtime) -and (Get-Item -LiteralPath $runtime).LastWriteTime -ge $proc.StartTime){
            $trace=(Get-Content -LiteralPath $runtime -Raw) -join ''
            if($trace -match '(?m)^PREVIEW '){throw 'Use a full -Probe run without a preview switch'}
            if($trace -match '(?m)^(?:HALT|BLOCKED) '){throw 'VM stopped. Inspect build\runtime.log'}
            if($trace -match '(?m)^CONTROL 1 mission7 .+ip=0x3ff36 '){
                $tail=$trace.Substring($trace.LastIndexOf('CONTROL 1 mission7 '))
                if([regex]::Matches($tail,'(?m)^TICK .*padlock=0 pos=').Count -ge 2 -and $current -match 'PROBE frame ms=200000 '){
                    $result=python -B tools/check_run.py --require-input
                    if($LASTEXITCODE){throw 'Opening validation failed'}
                    $result | Set-Content -LiteralPath 'build\opening-verification.json' -Encoding utf8
                    $result
                    return
                }
            }
        }
    }
    Start-Sleep -Seconds 2
}
throw 'Timed out waiting for a complete opening. Check the game pause state and logs.'
