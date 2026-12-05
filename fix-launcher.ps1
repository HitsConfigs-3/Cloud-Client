<#
  fix-launcher.ps1 -- recupera y blinda los EJECUTABLES del launcher de Cloud Client.

  Los dos .exe del build (build\bin\Release\CloudLoader.exe = launcher GUI e
  CloudInjector.exe = inyector de consola) desaparecen por DOS motivos distintos, y
  conviene no confundirlos:

    1) `cmake --build build --config Release --target CloudClient --clean-first`
       El generador de Visual Studio traduce `--clean-first` al target `clean`
       de la SOLUCION COMPLETA (no del target pedido): borra CloudLoader.exe,
       CloudInjector.exe y sus .obj, y despues solo compila CloudClient.
       -> Recompilar los dos con:  --target CloudInjector CloudLoader    (SIN --clean-first)

    2) Windows Defender los pone en cuarentena
       (Trojan:Win32/Sabsik.FL.A!ml  /  Behavior:Win32/DefenseEvasion.A!ml)
       porque el inyector hace OpenProcess + WriteProcessMemory +
       CreateRemoteThread y no esta firmado.
       -> Exclusion de carpeta en Defender (necesita administrador): este script.

  Uso (desde la raiz del repo):
      powershell -ExecutionPolicy Bypass -File .\fix-launcher.ps1
      powershell -ExecutionPolicy Bypass -File .\fix-launcher.ps1 -SkipExclude
      powershell -ExecutionPolicy Bypass -File .\fix-launcher.ps1 -NoBuild

  Deja un log en build\_launcher_build.log.
#>
[CmdletBinding()]
param(
  [switch]$SkipExclude,  # no tocar Defender: solo reconstruir los .exe
  [switch]$NoBuild,      # solo gestionar la exclusion, sin compilar
  [switch]$Elevated      # marca interna del relanzamiento con UAC
)

$ErrorActionPreference = 'Stop'

$Repo = Split-Path -Parent $MyInvocation.MyCommand.Definition
$Bin  = Join-Path $Repo 'build\bin\Release'
$Log  = Join-Path $Repo 'build\_launcher_build.log'

function Write-Log {
  param([string]$Message)
  $line = '[{0}] {1}' -f (Get-Date -Format 'HH:mm:ss'), $Message
  Write-Host $line
  try { Add-Content -LiteralPath $Log -Value $line -Encoding UTF8 } catch { }
}

$identity = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
$isAdmin  = $identity.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

# --- 1) Exclusion de Defender (necesita administrador) -----------------------
if (-not $SkipExclude -and -not $isAdmin) {
  Write-Log 'Sin privilegios: se relanza una ventana ELEVADA para poder excluir la carpeta.'
  try {
    $cmdArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"'), '-Elevated')
    if ($NoBuild) { $cmdArgs += '-NoBuild' }
    Start-Process -FilePath 'powershell.exe' -ArgumentList $cmdArgs -Verb RunAs | Out-Null
    Write-Log 'Ventana elevada lanzada: acepta el aviso de UAC y sigue alli el trabajo.'
    exit 0
  } catch {
    Write-Log ('No se pudo elevar: ' + $_.Exception.Message)
    Write-Log 'A mano: Seguridad de Windows > Proteccion antivirus y contra amenazas >'
    Write-Log '        Configuracion > Exclusiones > Agregar exclusion > Carpeta:'
    Write-Log ('        ' + $Repo)
  }
}

if (-not $SkipExclude) {
  try {
    $existing = @((Get-MpPreference).ExclusionPath)
    foreach ($path in @($Repo, $Bin)) {
      if ($existing -contains $path) { Write-Log ('Ya estaba excluida: ' + $path); continue }
      Add-MpPreference -ExclusionPath $path
      Write-Log ('Exclusion anadida: ' + $path)
    }
    Write-Log 'Defender ya no borrara CloudLoader.exe / CloudInjector.exe / CloudClient.dll de este repo.'
  } catch {
    Write-Log ('Exclusion fallida: ' + $_.Exception.Message)
  }
}

# --- 2) Recompilar los ejecutables (SIN --clean-first) -----------------------
if (-not $NoBuild) {
  if (-not (Test-Path (Join-Path $Repo 'build\CMakeCache.txt'))) {
    Write-Log 'No hay build configurado (falta build\CMakeCache.txt). Nada que compilar.'
  } else {
    Write-Log 'Compilando CloudInjector + CloudLoader (config Release)...'
    Push-Location $Repo
    try {
      $output = & cmake --build build --config Release --target CloudInjector CloudLoader 2>&1
      $code = $LASTEXITCODE
      foreach ($raw in $output) {
        $text = [string]$raw
        if ($text -match 'error|Error|ERROR|aviso|warning|->') { Write-Log $text }
      }
      Write-Log ('cmake termino con codigo ' + $code)
    } catch {
      Write-Log ('Build fallido: ' + $_.Exception.Message)
    } finally {
      Pop-Location
    }
  }
}

# --- 3) Verificacion de los tres binarios -----------------------------------
$allOk = $true
foreach ($name in @('CloudLoader.exe', 'CloudInjector.exe', 'CloudClient.dll')) {
  $file = Join-Path $Bin $name
  if (Test-Path $file) {
    $info = Get-Item $file
    Write-Log ('OK    {0,-16} {1,9} bytes   {2}' -f $name, $info.Length, $info.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))
  } else {
    $allOk = $false
    Write-Log ('FALTA {0}' -f $name)
  }
}
if ($allOk) {
  Write-Log 'Listo: launcher, inyector y cliente en build\bin\Release.'
  Write-Log 'Recuerda: [launcher] dllUrl= vacio en CloudLoader.ini (o el CloudLoader.ini historico) => se inyecta la CloudClient.dll LOCAL.'
} else {
  Write-Log 'Falta algun binario: revisa los errores de arriba.'
}

if ($Elevated) {
  Write-Host ''
  Read-Host 'Pulsa ENTER para cerrar esta ventana' | Out-Null
}
