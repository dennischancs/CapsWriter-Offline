<#
.SYNOPSIS
Builds the Windows x64 CapsWriter GUI and its update ZIP.
.EXAMPLE
.\build-win-gui.ps1
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

function Invoke-BuildCommand {
    $program, $buildArguments = $args
    & $program @buildArguments
    if ($LASTEXITCODE -ne 0) {
        throw "$program failed with exit code $LASTEXITCODE."
    }
}

Push-Location -LiteralPath $PSScriptRoot
try {
    Invoke-BuildCommand python.exe -m venv build/gui-venv
    $guiPython = Join-Path $PSScriptRoot 'build/gui-venv/Scripts/python.exe'
    Invoke-BuildCommand $guiPython -m pip install -r requirements-win-gui.txt 'pyinstaller==6.22.3'
    Invoke-BuildCommand $guiPython scripts/build-win-runtime.py --output build/runtime/capswriter-runtime.bin
    $payload = (Resolve-Path -LiteralPath build/runtime/capswriter-runtime.bin).Path
    Invoke-BuildCommand cmake.exe -S win32/CapsWriter -B build/gui -G 'Visual Studio 18 2026' -A x64 "-DCAPSWRITER_RUNTIME_PAYLOAD:FILEPATH=$payload"
    Invoke-BuildCommand cmake.exe --build build/gui --config Release --parallel
    Invoke-BuildCommand ctest.exe --test-dir build/gui -C Release --output-on-failure --no-tests=error
    Invoke-BuildCommand $guiPython -X utf8 -m unittest discover -s tests -p '*_test.py'
    Invoke-BuildCommand $guiPython scripts/package-win-gui.py --gui build/gui/Release/capswriter.exe --output build/CapsWriter-Windows-GUI-x64.zip
} finally {
    Pop-Location
}
