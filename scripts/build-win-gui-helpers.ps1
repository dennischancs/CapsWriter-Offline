param(
    [Parameter(Mandatory = $true)]
    [string]$OutputDir,
    [string]$Python = "python"
)

$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $true
$output = [IO.Path]::GetFullPath($OutputDir)
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build/win-gui-helpers"
$icon = Join-Path $root "win32/CapsWriter/assets/icon.ico"
$variant = Join-Path $root "core/server/engines/mlx/variant.py"
$runtimeHook = Join-Path $root "scripts/win_gui_runtime_hook.py"
New-Item -ItemType Directory -Force -Path $output, $build | Out-Null

$oldPath = $env:PATH
Push-Location $root
try {
    # Conda's OpenSSL DLLs must come from the Python installation used to build.
    $pythonDlls = & $Python -c "import sys; from pathlib import Path; print(Path(sys.base_prefix) / 'Library' / 'bin')"
    if (Test-Path -LiteralPath $pythonDlls -PathType Container) {
        $env:PATH = "$pythonDlls;$env:PATH"
    }
    $common = @(
        '-m', 'PyInstaller', '--onefile', '--noconfirm', '--clean',
        '--distpath', $output, '--workpath', $build, '--specpath', $build,
        '--paths', $root, '--icon', $icon, '--python-option', 'utf8',
        '--runtime-hook', $runtimeHook
    )
    $batchOptions = @(
        '--name', 'batch_transcribe', '--exclude-module', 'config_client',
        '--hidden-import', 'markdown',
        '--hidden-import', 'tkhtmlview', '--hidden-import', 'pyclip',
        '--hidden-import', 'pynput', '--hidden-import', 'sounddevice',
        '--hidden-import', 'ollama', '--hidden-import', 'openai',
        '--hidden-import', 'keyboard', '--hidden-import', 'requests'
    )
    & $Python @common @batchOptions batch_transcribe.py
    & $Python @common --name config_form --add-data "${variant}:server/engines/mlx" core/tools/config_form.py
    # The supported Windows service reads these Python sources outside its frozen executable.
    foreach ($relative in @(
        'core/server/engines/windows_models.py', 'core/server/engines/factory.py',
        'core/server/worker/check_model.py', 'core/server/worker/model_loader.py',
        'core/server/worker/process_manager.py'
    )) {
        $destination = Join-Path $output $relative
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
        Copy-Item -LiteralPath (Join-Path $root $relative) -Destination $destination -Force
    }
} finally {
    $env:PATH = $oldPath
    Pop-Location
}
