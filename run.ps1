param([ValidateSet('VCS','LCS')][string]$Play,
      [ValidateSet('Standalone','SALF')][string]$HostTest,
      [switch]$LcsTest,[switch]$LcsInstallTest,[switch]$BackupAndRepair,[switch]$LcsStoryTest,[switch]$VerifyCommands,[ValidateSet('pages','store','resume','resume-cycle','resume-cancel','reload','delete')][string]$SaveTest,[switch]$WeatherTest,[switch]$AutoVCS,[switch]$MenuTest,[switch]$TrailsTest,[switch]$GraphicsTest,[switch]$Build,[switch]$Prepare,[switch]$Test,[switch]$VerifyOriginal,[switch]$NoLaunch,[switch]$Probe,[switch]$MissionTail,[switch]$Smoke,[switch]$TrafficTest,[switch]$ConsoleTest,[switch]$PagerTest,[switch]$MissionTest,[switch]$FailureTest,[switch]$ArmedFailureTest,[switch]$WorldTest,[switch]$JetSkiTest,[switch]$IdeTest,[switch]$PedTest,[switch]$DebugConsole,[ValidateRange(-1,139)][int]$OfficeAt=-1,[switch]$ShowLogos,[switch]$TraceOnly,[switch]$Exploration,[switch]$Strict,[switch]$BackgroundTest,[switch]$WidescreenTest,[switch]$StoryTest,[switch]$CampaignTest,[switch]$CampaignResume,[ValidatePattern('^[A-Za-z0-9_]{1,8}$')][string]$Scene,[switch]$SceneSweep,[switch]$SkipScenes,[switch]$MapTest,[ValidateSet('SA','III','VC','LCS')][string]$SwitchTest,[switch]$FromVCS,[ValidateRange(1,10)][int]$SwitchCycles=1)
$ErrorActionPreference='Stop'
# A CMD launched by PowerShell 7 can pass its module path to Windows PowerShell.
Import-Module -Name "$PSHOME\Modules\Microsoft.PowerShell.Utility"
if ($Play) {
    if ($PSBoundParameters.Count -ne 1) {throw 'Play starts a manual debug session. Pass only -Play VCS or -Play LCS.'}
    $DebugConsole=$true
    if ($Play -eq 'VCS') { $AutoVCS=$true } else { $LcsStoryTest=$true }
}
if ($LcsStoryTest) { $LcsInstallTest = $true }
if ($BackupAndRepair -and !$LcsInstallTest) {throw 'BackupAndRepair requires LcsInstallTest or LcsStoryTest.'}
if ($LcsTest -and $LcsInstallTest) {throw "Select a single LCS test."}
if ($LcsTest -or $LcsInstallTest) {
    $allowed = @('Play', 'LcsTest', 'LcsInstallTest', 'LcsStoryTest', 'BackupAndRepair', 'GraphicsTest', 'Probe', 'Build', 'Test', 'NoLaunch', 'BackgroundTest', 'DebugConsole', 'Strict', 'MenuTest')
    if ($LcsStoryTest) { $allowed += 'TrafficTest' }
    if ($LcsStoryTest -and $SaveTest -in 'store','resume','resume-cycle') { $allowed += 'SaveTest' }
    if ($PSBoundParameters.Keys | Where-Object { $_ -notin $allowed }) {throw 'Use one LCS test without other conversion or gameplay options.'}
    $MenuTest = $true
    $DebugConsole = $true
    $Strict = $true
}
if ($SwitchTest -eq 'LCS') {
    if ($SaveTest -or $ConsoleTest -or $WorldTest -or $Smoke -or $TrafficTest -or $WeatherTest) {throw 'Use a separate session for Stories switching.'}
    $FromVCS=$true
    $DebugConsole=$true
    $Strict=$true
}
if ($FromVCS -and (!$SwitchTest -or $SaveTest)) {throw 'Use FromVCS with SwitchTest and no SaveTest.'}
if ($SwitchCycles -gt 1 -and !$FromVCS) {throw 'SwitchCycles requires FromVCS.'}
if ($SwitchTest) {
    if ($AutoVCS -or $MenuTest -or $Scene -or ($SaveTest -and $SaveTest -notin 'reload','resume') -or $MissionTest -or $StoryTest -or $TrailsTest) {throw 'Use a separate session for title switching.'}
    $Probe=$true
}
if($TrafficTest){$Probe=$true;$MenuTest=$true}
if($GraphicsTest){$BackgroundTest=$true;$Probe=$true;$MenuTest=$true}
if($TrailsTest){$BackgroundTest=$true;$Probe=$true}
if($WidescreenTest){$BackgroundTest=$true;$Probe=$true}
if($CampaignResume){
    if(!(Test-Path -LiteralPath "$PSScriptRoot\build\campaign-lab\GTAVCSsf1.b" -PathType Leaf)){throw 'No campaign lab checkpoint.'}
    $CampaignTest=$true
}
if($ArmedFailureTest){$FailureTest=$true}
if($FailureTest){
    if($CampaignTest -or $StoryTest -or $SaveTest -or $MapTest -or $Exploration -or $SwitchTest -or $AutoVCS){
        throw 'FailureTest requires a separate strict new game.'
    }
    $MissionTest=$true
    $Strict=$true
    $MenuTest=$true
}
if($CampaignTest){$StoryTest=$true;$Strict=$true;$MenuTest=$true}
if($StoryTest -or $MapTest){$MissionTest=$true}
if($PedTest){
    if($IdeTest -or $AutoVCS -or $WeatherTest -or $SaveTest){throw 'PedTest needs a separate session.'}
    $WorldTest=$true
    $MenuTest=$true
}
if($IdeTest -or $JetSkiTest){
    if($AutoVCS -or $WeatherTest -or $SaveTest){throw 'IdeTest needs a separate session.'}
    $WorldTest=$true
    $MenuTest=$true
}
if($PagerTest){
    if($Scene -or $MissionTest -or $SaveTest -or $ConsoleTest -or $WorldTest -or $WeatherTest -or $MissionTail -or $OfficeAt -ge 0 -or $Smoke -or $AutoVCS){throw 'PagerTest needs a separate session.'}
    $Probe=$true
    $MenuTest=$true
}
if($SkipScenes -and !$SceneSweep -and !$Scene){throw 'SkipScenes requires a preview.'}
if($SceneSweep -or $Scene){
    if($SaveTest -or $MissionTest -or $WorldTest -or $Smoke -or $ConsoleTest -or $MissionTail -or $OfficeAt -ge 0){throw 'Use a separate scene preview session.'}
    if(!$Scene){$Scene='ALL'}
    $MenuTest=$true
    $Exploration=$true
}
if($TraceOnly -and $OfficeAt -lt 0){throw 'TraceOnly requires an OfficeAt preview.'}
if($SaveTest){
    if($AutoVCS -or $Smoke -or $ConsoleTest -or $MissionTest -or $WorldTest -or $WeatherTest -or $MissionTail -or $OfficeAt -ge 0){throw 'SaveTest needs a separate session.'}
    $Probe=$true
    if($SaveTest -eq 'reload' -and !$SwitchTest){$MenuTest=$true}
    if($SaveTest -eq 'store' -and !$LcsStoryTest){$MissionTest=$true;$MenuTest=$true}
}
Set-Location -LiteralPath $PSScriptRoot
if ($PSScriptRoot -ne 'D:\dev\salf_ext') {throw "This build is bound to D:\dev\salf_ext"}
$game=Join-Path $PSScriptRoot 'build\sandbox'
$exe=Join-Path $game 'SASR.exe'
foreach ($legacy in 'SASF','SALF-VCS','SALF-STORIES') {
    if (Get-Process -Name $legacy -ErrorAction SilentlyContinue | Where-Object Path -eq (Join-Path $game "$legacy.exe")) { throw 'Close the previous sandbox first.' }
}
if (!$Play -and ($Build -or $Prepare -or !$NoLaunch) -and (Get-Process -Name SASR -ErrorAction SilentlyContinue | Where-Object Path -eq $exe)) {throw 'Close the running lab first.'}
function Invoke-LabTool {
    param([string]$Program,[string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {throw "$Program failed ($LASTEXITCODE)"}
}
function Test-SandboxPlugin([string]$Path) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf) -or !(Test-Path -LiteralPath build/SASR.asi -PathType Leaf)) {return $false}
    return (Get-FileHash -LiteralPath $Path).Hash -eq (Get-FileHash -LiteralPath build/SASR.asi).Hash
}
if ($HostTest) {
    if ($PSBoundParameters.Keys | Where-Object { $_ -notin 'HostTest','Build','NoLaunch' }) {
        throw 'HostTest accepts only Build and NoLaunch.'
    }
    $lab = if ($HostTest -eq 'SALF') { 'integrated' } else { 'standalone' }
    $target = Join-Path $game "$lab\SASR.exe"
    if ($Build) { Invoke-LabTool ninja @('all') }
    $lock = [IO.File]::Open((Join-Path $PSScriptRoot 'build\sandbox-launch.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    try {
        if (Get-Process -Name SASR -ErrorAction SilentlyContinue | Where-Object Path -eq $target) {
            throw 'The selected host test is running.'
        }
        $options = @('-B','-m','tools.Build.host_lab',$lab)
        if (!$NoLaunch) { $options += '--run' }
        Invoke-LabTool python $options
    } finally {
        $lock.Dispose()
    }
    return
}
if ($Prepare) {
    foreach($script in @('disc','player_assets','cast','cutscenes','city','world_index','roster','script_assets','sandbox')){
        $module = if ($script -eq 'sandbox') { 'tools.Build.sandbox' } else { "tools.Assets.$script" }
        Invoke-LabTool python @('-B','-m',$module)
    }
    $Build=$true
}
if ($Build) { Invoke-LabTool ninja @('install') }
if ($Test) { Invoke-LabTool ninja @('test') }
if ($VerifyOriginal){
    Invoke-LabTool python @('-B','-m','tools.Build.sandbox','--verify')
}
if ($NoLaunch) {return}
# A second launcher can finish building while the first is starting up.
# Serialize probe rotation and WindowedMode configuration until the PID exists.
$launchLock = $null
if (!$Play) {
    $launchLock = [IO.File]::Open((Join-Path $PSScriptRoot 'build\sandbox-launch.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
}
try {
    if ($Play) {
        # Reuse the installed image. Each process reserves its own profile during host attachment.
        $plugin=Join-Path $game 'scripts\SASR.asi'
        if (!(Test-Path -LiteralPath $plugin -PathType Leaf) -or
            ![Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($plugin)).Contains(' -stories-multi')) {
            throw 'Install the multi-instance build with ninja install before playing.'
        }
    } else {
        if (Get-Process -Name SASR -ErrorAction SilentlyContinue | Where-Object Path -eq $exe) {throw 'Sandbox already running.'}
        # The frontend must be reachable before a player has converted the DLC.
        $checkMode = if ($Smoke -or $MissionTest -or $WeatherTest -or $WorldTest -or $Scene -or $ConsoleTest -or ($SaveTest -and !$LcsStoryTest) -or $AutoVCS -or $MissionTail -or $OfficeAt -ge 0) { '--check' } else { '--check-host' }
        Invoke-LabTool python @('-B','-m','tools.Build.sandbox',$checkMode)
        $plugin=Join-Path $game 'scripts\SASR.asi'
        foreach ($legacy in 'scripts\SASF.asi','scripts\SALF.VCS.asi','scripts\SALF.STORIES.asi','VCSDisplay.asi') {
            if (Test-Path -LiteralPath (Join-Path $game $legacy)) {throw 'Use .\run.ps1 -Build to migrate the sandbox.'}
        }
        if (!(Test-SandboxPlugin $plugin)) {
            # The menu shortcuts can deploy a newer build. Keep test runs tied to their requested build.
            if ($PSBoundParameters.Keys | Where-Object { $_ -ne 'DebugConsole' }) {throw 'Use .\run.ps1 -Build first.'}
            Write-Host 'Updating the Stories sandbox plugin...'
            Invoke-LabTool ninja @('install')
            if (!(Test-SandboxPlugin $plugin)) {throw 'Sandbox plugin still differs from build\SASR.asi after ninja install.'}
        }
        if (Test-Path -LiteralPath build/lcs-runtime.log -PathType Leaf) {
            try { Invoke-LabTool python @('-B','-m','tools.Validation.progress_lcs_evidence') }
            catch { Write-Warning "LCS progress evidence capture failed. $($_.Exception.Message)" }
        }
        if (Test-Path build/runtime.log){
            try { Invoke-LabTool python @('-B','-m','tools.Validation.progress_evidence') }
            catch { Write-Warning "Progress evidence capture failed. $($_.Exception.Message)" }
            Copy-Item -LiteralPath build/runtime.log -Destination build/previous.log -Force
        }
    }
    $launch=@{FilePath=$exe;WorkingDirectory=$game;PassThru=$true}
    if($Play){$launch.ArgumentList='-stories-multi'}
    if($MissionTail -and $OfficeAt -ge 0){throw 'Select one preview mode.'}
    if($Smoke -and ($MissionTail -or $OfficeAt -ge 0)){throw 'Smoke requires the normal mission path.'}
    if($ConsoleTest -and ($Smoke -or $OfficeAt -ge 0 -or $MissionTail)){throw 'ConsoleTest drives F10 and requires its own test session.'}
    if($WorldTest -and ($MissionTest -or $ConsoleTest -or $Smoke -or $OfficeAt -ge 0 -or $MissionTail)){throw 'WorldTest needs a separate session.'}
    if($MissionTest -and ($ConsoleTest -or $Smoke -or $OfficeAt -ge 0 -or $MissionTail)){throw 'MissionTest needs a separate session.'}
    if($WeatherTest -or $WorldTest -or $MissionTest -or $Probe -or $Smoke -or $ConsoleTest -or $OfficeAt -ge 0 -or $MissionTail){
        & (Join-Path $PSScriptRoot 'tools\Build\Reset-ProbeFrames.ps1')
        $launch.ArgumentList='-stories-probe'
        if($MissionTail){$launch.ArgumentList+=' -stories-tail'}
        if($OfficeAt -ge 0){$launch.ArgumentList+=" -stories-office=$OfficeAt"}
    }
    if($Scene){
        $launch.ArgumentList=($launch.ArgumentList+" -stories-scene="+$Scene.ToUpperInvariant()).Trim()
        if($SceneSweep){$launch.ArgumentList+=' -stories-sweep'}
        if($SkipScenes){$launch.ArgumentList+=' -stories-skip-scenes'}
    }
    if($StoryTest){$launch.ArgumentList+=' -stories-story-test'}
    if($CampaignTest){$launch.ArgumentList+=' -stories-campaign-test'}
    if($CampaignResume){$launch.ArgumentList+=' -stories-campaign-resume'}
    if($MapTest){$launch.ArgumentList+=' -stories-map-test'}
    if($Exploration -and $Strict){throw 'Choose either Strict or Exploration.'}
    if($Strict){$launch.ArgumentList=($launch.ArgumentList+' -stories-strict').Trim()}
    if($Exploration){$launch.ArgumentList=($launch.ArgumentList+' -stories-exploration').Trim()}
    if($WorldTest){$launch.ArgumentList+=' -stories-world-test'}
    if($PedTest){$launch.ArgumentList+=' -stories-ped-test'}
    if($JetSkiTest){$launch.ArgumentList+=' -stories-jetski-test'}
    if($IdeTest){$launch.ArgumentList+=' -stories-ide-test'}
    if($MissionTest){$launch.ArgumentList+=' -stories-mission-test'}
    if($FailureTest){$launch.ArgumentList+=' -stories-failure-test'}
    if($ArmedFailureTest){$launch.ArgumentList+=' -stories-armed-failure-test'}
    if($ConsoleTest){$launch.ArgumentList+=' -stories-console-test'}
    if($PagerTest){$launch.ArgumentList+=' -stories-pager-test'}
    if($TrafficTest){$launch.ArgumentList+=' -stories-traffic-test'}
    if($Smoke){$launch.ArgumentList+=' -stories-smoke'}
    if($DebugConsole){$launch.ArgumentList=($launch.ArgumentList+' -stories-debug').Trim()}
    if($WidescreenTest){$launch.ArgumentList+=' -stories-wide-test'}
    if($WeatherTest){$launch.ArgumentList=($launch.ArgumentList+' -stories-weather-test').Trim()}
    if($GraphicsTest){$launch.ArgumentList+=' -stories-graphics-test'}
    if($TrailsTest){$launch.ArgumentList+=' -stories-trails-test'}
    if($LcsStoryTest){$launch.ArgumentList=($launch.ArgumentList+' -stories-lcs-story').Trim()}
    if($LcsInstallTest){$launch.ArgumentList=($launch.ArgumentList+' -stories-lcs-install').Trim()}
    if($BackupAndRepair){$launch.ArgumentList+=' -stories-backup-and-repair'}
    if($LcsTest){$launch.ArgumentList=($launch.ArgumentList+' -stories-lcs-test').Trim()}
    if($VerifyCommands){$launch.ArgumentList=($launch.ArgumentList+' -stories-verify-commands').Trim()}
    if($MenuTest){$launch.ArgumentList=($launch.ArgumentList+" -stories-menu-test").Trim()}
    if($SwitchTest){$launch.ArgumentList+=' -stories-trace-only -stories-switch='+@{SA=0;III=1;VC=2;LCS=5}[$SwitchTest]}
    if($FromVCS){$launch.ArgumentList+=" -stories-from-vcs=$SwitchCycles"}
    if($AutoVCS){$launch.ArgumentList=($launch.ArgumentList+" -stories-auto").Trim()}
    if($TraceOnly){$launch.ArgumentList+=' -stories-trace-only'}
    if($ShowLogos){$launch.ArgumentList=($launch.ArgumentList+" -stories-show-logos").Trim()}
    if($SaveTest){
        $scratch=Join-Path $PSScriptRoot 'build\save-regression'
        if($LcsStoryTest){$scratch=Join-Path $PSScriptRoot 'build\lcs-save-regression'}
        if(!(Test-Path -LiteralPath $scratch)){New-Item -ItemType Directory -Path $scratch|Out-Null}
        if((Get-Item -LiteralPath $scratch).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Unsafe test path'}
        $launch.ArgumentList+=" -stories-save-$SaveTest"
    }
    # Limit this machine's Vulkan recording-layer workaround to our lab DXVK.
    $wrapper=Join-Path $game 'd3d9.dll'
    $previousLayers=$env:VK_LOADER_LAYERS_DISABLE
    try {
        if ((Test-Path -LiteralPath $wrapper) -and (Get-FileHash -LiteralPath $wrapper).Hash -eq '0349923A6618F2383451C170A0F24D9C8F328392179ACA71826A853655982405') {
            $env:VK_LOADER_LAYERS_DISABLE=(@($previousLayers,'VK_LAYER_bandicam_helper') | Where-Object {$_}) -join ','
        }
        if($BackgroundTest){
            $flags = @(($launch.ArgumentList+' -stories-background-test').Trim() -split ' +')
            $testId = python -B -m tools.Validation.background @flags
            if($LASTEXITCODE){throw 'Private desktop launch failed.'}
            [pscustomobject]@{Id=[int]$testId;Path=$exe}
        } else {
            Start-Process @launch | Select-Object Id,Path
        }
    } finally {
        $env:VK_LOADER_LAYERS_DISABLE=$previousLayers
    }
} finally {
    if ($launchLock) { $launchLock.Dispose() }
}
