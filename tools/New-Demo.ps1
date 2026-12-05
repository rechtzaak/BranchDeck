param([string]$Destination = (Join-Path $PWD 'branchdeck-demo'))
$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath $Destination) { throw 'Choose a destination that does not exist.' }
$git = (Get-Command git.exe -CommandType Application -ErrorAction Stop).Source
$base = Join-Path (Split-Path -Parent $PSScriptRoot) 'demo'
$folder = (New-Item -ItemType Directory -Path $Destination).FullName
function DemoGit {
    & $git -C $folder -c user.name='BranchDeck Demo' -c user.email='demo@example.invalid' @args
    if ($LASTEXITCODE -ne 0) { throw ('git failed with exit code ' + $LASTEXITCODE) }
}
Copy-Item -LiteralPath (Join-Path $base 'index.html'), (Join-Path $base 'package.json'), (Join-Path $base 'package-lock.json') -Destination $folder
Set-Content -LiteralPath (Join-Path $folder '.gitignore') -Value 'node_modules/'
DemoGit init -b main
DemoGit add -- .
DemoGit commit -m 'Baseline checkout'
DemoGit switch -c feature/checkout
$html = Get-Content -LiteralPath (Join-Path $folder 'index.html') -Raw
$html.Replace('BASELINE / MAIN','EXPERIMENT / CHECKOUT').Replace('Checkout: standard','Checkout: express').Replace('#7ee7c9','#c7adff') |
    Set-Content -LiteralPath (Join-Path $folder 'index.html') -Encoding UTF8
DemoGit add -- index.html
DemoGit commit -m 'Express checkout experiment'
DemoGit switch main
Write-Host "Open this Git folder in BranchDeck: $folder"
