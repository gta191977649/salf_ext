# Called under run.ps1's launch lock. Only the numbered snapshots are disposable.
$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
$path = $root
foreach ($name in 'build','sandbox','probe') {
    $path = Join-Path $path $name
    if ($name -eq 'probe' -and !(Test-Path -LiteralPath $path)) {
        New-Item -ItemType Directory -Path $path | Out-Null
    }
    $item = Get-Item -LiteralPath $path -Force
    if (!$item.PSIsContainer -or $item.FullName -ne $path -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected probe directory: $path"
    }
}
$exe = Join-Path $root 'build\sandbox\SALF-STORIES.exe'
if (Get-Process -Name SALF-STORIES -ErrorAction SilentlyContinue | Where-Object Path -eq $exe) {
    throw 'Cannot replace snapshots from a running sandbox.'
}
foreach ($file in Get-ChildItem -LiteralPath $path -File -Filter '*.bmp') {
    if ($file.Name -match '^[0-9]+\.bmp$' -and $file.DirectoryName -eq $path -and
        !($file.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $file.FullName
    }
}
