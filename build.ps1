# Builds Freepad into dist\Freepad.
#   .\build.ps1              the program
#   .\build.ps1 -Test        the tests as well
#   .\build.ps1 -Installer   and the installer, into releases\ (with -UpdateUrl also its .sig, by the release key)
#   .\build.ps1 -Installer -Sign <thumbprint>   both signed, with a certificate from your own certificate store
#   .\build.ps1 -UpdateUrl https://…            where "Check for updates" looks; nowhere without it
param([switch]$Test, [switch]$Installer, [string]$Sign, [string]$TimeServer = "http://timestamp.digicert.com", [string]$UpdateUrl = "", [string]$Tools = $(if ($env:EGBUILDTOOLS) { $env:EGBUILDTOOLS } else { "D:\EGBuildTools" }))
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed ($LASTEXITCODE)" } }
function Protect-File($file) {  # signs it, if there is something to sign with
    if (-not $Sign) { return }
    $tool = Get-Command signtool.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
    if (-not $tool) { $tool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName }
    if (-not $tool) { throw "signtool.exe isn't here. It comes with the Windows SDK." }
    & $tool sign /q /sha1 $Sign /fd SHA256 /tr $TimeServer /td SHA256 /d "Freepad" $file; Check "Signing $file"
}

$qt = Get-ChildItem "$Tools\Qt\6.*\mingw_64\bin\windeployqt.exe" -ErrorAction SilentlyContinue | Sort-Object { [version]$_.Directory.Parent.Parent.Name } | Select-Object -Last 1
if (-not $qt) { throw "Qt isn't in $Tools. Run setup.ps1 first." }
$qtDir = $qt.Directory.Parent.FullName
$mingw = (Get-ChildItem "$Tools\Qt\Tools\mingw*_64\bin\g++.exe" | Select-Object -Last 1).DirectoryName
$kf = "$Tools\kf"
if (-not (Test-Path "$kf\bin\libKF6SyntaxHighlighting.dll")) { throw "The syntax engine isn't in $kf. Run setup.ps1 first." }
$old = $env:PATH
$env:PATH = "$mingw;$Tools\py\Scripts;$qtDir\bin;$kf\bin;$env:SystemRoot\System32;$env:SystemRoot"
try {
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qtDir;$kf" "-DCMAKE_CXX_COMPILER=$mingw\g++.exe" "-DFREEPAD_UPDATE_URL=$UpdateUrl" | Out-Null; Check "cmake"
    cmake --build build; Check "The build"
    if ($Test) {
        $env:PATH = "$env:PATH;$old"  # they run whatever compilers there are
        foreach ($suite in "freepadtests", "freepadfeatures", "freepadmoving", "freepadmaths", "freepadsizes", "freepadextras", "freepadpdf") {
            $p = Start-Process "build\$suite.exe" -ArgumentList "-o", "build\$suite.txt,txt" -PassThru -Wait -NoNewWindow
            Get-Content "build\$suite.txt" | Select-String "^FAIL|^Totals|   Actual|   Expected"
            if ($p.ExitCode -ne 0) { throw "Tests failed; see build\$suite.txt" }
        }
    }
    $out = "dist\Freepad"
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    New-Item -ItemType Directory $out | Out-Null
    Copy-Item build\Freepad.exe, "$kf\bin\libKF6SyntaxHighlighting.dll" $out
    strip "$out\Freepad.exe"; Check "strip"
    strip "$out\libKF6SyntaxHighlighting.dll"; Check "strip"
    windeployqt --release --no-translations --no-opengl-sw --no-system-d3d-compiler --compiler-runtime --verbose 0 "$out\Freepad.exe" "$out\libKF6SyntaxHighlighting.dll"; Check "windeployqt"
    foreach ($d in "generic", "networkinformation", "styles", "iconengines") { if (Test-Path "$out\$d") { Remove-Item -Recurse -Force "$out\$d" } }
    # Windows' own encryption is enough for the assistant and for updates
    Get-ChildItem "$out\tls" -Filter *.dll | Where-Object Name -ne "qschannelbackend.dll" | Remove-Item
    foreach ($d in "Qt6Svg.dll") { if (Test-Path "$out\$d") { Remove-Item -Force "$out\$d" } }
    Copy-Item LICENSE "$out\LICENSE.txt"
    Copy-Item THIRD-PARTY.txt $out
    Copy-Item -Recurse licenses $out
    Protect-File "$out\Freepad.exe"
    "{0}: {1:N1} MB" -f $out, ((Get-ChildItem -Recurse $out | Measure-Object Length -Sum).Sum / 1MB)
    if ($Installer) {
        $iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 7\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 7\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
        if (-not $iscc) { throw "Inno Setup isn't installed (winget install JRSoftware.InnoSetup)." }
        $version = (Select-String CMakeLists.txt -Pattern 'VERSION (\d+\.\d+\.\d+)').Matches[0].Groups[1].Value
        & $iscc /Qp "/DAppVersion=$version" installer\Freepad.iss; Check "The installer"
        Protect-File "releases\Freepad-Setup-$version.exe"
        Get-Item "releases\Freepad-Setup-$version.exe" | ForEach-Object { "{0}: {1:N1} MB" -f $_.Name, ($_.Length / 1MB) }
        # a release: Freepad installs it as an update only with the release key's signature, the .sig beside it
        if ($UpdateUrl) { & "$PSScriptRoot\tools\release-key.ps1" -Sign "releases\Freepad-Setup-$version.exe" -Version $version }
    }
} finally { $env:PATH = $old }
