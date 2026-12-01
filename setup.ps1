# Gets everything needed to build Freepad into one folder: Python tools (cmake, ninja, aqt), Qt, the MinGW compiler
# and KDE's syntax highlighting engine. Nothing is installed elsewhere; delete the folder to be rid of it.
# Needs Python 3.10+ and Perl (the one that comes with Git for Windows will do).
param([string]$Tools = $(if ($env:EGBUILDTOOLS) { $env:EGBUILDTOOLS } else { "D:\EGBuildTools" }), [string]$Qt = "6.10.3", [string]$Kf = "6.32.0")
$ErrorActionPreference = "Stop"
if ($Tools -match "\s") { throw "Choose a folder without spaces in its path; the compiler tools don't like them." }
function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed ($LASTEXITCODE)" } }
New-Item -ItemType Directory -Force $Tools, "$Tools\src" | Out-Null

if (-not (Test-Path "$Tools\py\Scripts\aqt.exe")) {
    python -m venv "$Tools\py"; Check "venv"
    & "$Tools\py\Scripts\python" -m pip install -q aqtinstall cmake ninja truststore; Check "pip"
    # use Windows' own certificates, so it also works behind antivirus programs that look into TLS
    "import truststore`ntruststore.inject_into_ssl()" | Set-Content "$Tools\py\Lib\site-packages\sitecustomize.py" -Encoding ASCII
}
if (-not (Test-Path "$Tools\Qt\$Qt\mingw_64")) {
    & "$Tools\py\Scripts\aqt" install-qt windows desktop $Qt win64_mingw --archives qtbase -O "$Tools\Qt"; Check "Qt"
}
if (-not (Test-Path "$Tools\Qt\Tools\mingw1310_64")) {
    & "$Tools\py\Scripts\aqt" install-tool windows desktop tools_mingw1310 -O "$Tools\Qt"; Check "MinGW"
}

if (-not (Test-Path "$Tools\kf\bin\libKF6SyntaxHighlighting.dll")) {
    $qtDir = "$Tools\Qt\$Qt\mingw_64"
    $perl = (Get-Command perl -ErrorAction SilentlyContinue).Source
    if (-not $perl) { $perl = "$env:ProgramFiles\Git\usr\bin\perl.exe" }
    if (-not (Test-Path $perl)) { throw "Perl is needed to build the syntax engine; Git for Windows brings one." }
    $series = $Kf -replace '\.\d+$', ''
    foreach ($n in "extra-cmake-modules", "syntax-highlighting") {
        $file = "$n-$Kf.tar.xz"
        $at = "https://download.kde.org/stable/frameworks/$series/$file"
        Invoke-WebRequest $at -OutFile "$Tools\src\$file"
        $want = ((Invoke-WebRequest "$at.sha256" -UseBasicParsing).ToString() -split '\s+')[0]
        if ((Get-FileHash "$Tools\src\$file" -Algorithm SHA256).Hash -ne $want.ToUpper()) { throw "$file isn't what KDE published." }
        tar -xf "$Tools\src\$file" -C "$Tools\src"; Check "tar"
    }
    # translations would need Qt's Linguist tools
    $s = "$Tools\src\syntax-highlighting-$Kf"
    (Get-Content "$s\CMakeLists.txt") -notmatch 'ecm_install_po_files_as_qm|include\(ECMPoQmTools\)' | Set-Content "$s\CMakeLists.txt" -Encoding utf8
    (Get-Content "$s\src\lib\CMakeLists.txt") -notmatch 'ecm_create_qm_loader' | Set-Content "$s\src\lib\CMakeLists.txt" -Encoding utf8
    $old = $env:PATH
    $env:PATH = "$Tools\Qt\Tools\mingw1310_64\bin;$Tools\py\Scripts;$qtDir\bin;$env:SystemRoot\System32;$env:SystemRoot"
    try {
        cmake -S "$Tools\src\extra-cmake-modules-$Kf" -B "$Tools\src\b-ecm" -G Ninja "-DCMAKE_INSTALL_PREFIX=$Tools\kf" "-DCMAKE_PREFIX_PATH=$qtDir" -DBUILD_TESTING=OFF -DBUILD_DOC=OFF; Check "cmake"
        cmake --install "$Tools\src\b-ecm"; Check "ECM"
        cmake -S $s -B "$Tools\src\b-ksh" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$Tools\kf" "-DCMAKE_PREFIX_PATH=$qtDir;$Tools\kf" "-DPERL_EXECUTABLE=$perl" -DBUILD_TESTING=OFF -DQRC_SYNTAX=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6Quick=ON; Check "cmake"
        cmake --build "$Tools\src\b-ksh"; Check "The syntax engine"
        cmake --install "$Tools\src\b-ksh"; Check "The syntax engine"
    } finally { $env:PATH = $old }
}
"Ready. Now: .\build.ps1"
