# Monta o launcher com o compilador que ja vem no Windows: powershell -File launcher\montar.ps1 [-Saida pasta]
param([string]$Saida = (Join-Path $PSScriptRoot '..\build\launcher'))
$ErrorActionPreference = 'Stop'
$net = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319'
$wpf = Join-Path $net 'WPF'
$raiz = Split-Path $PSScriptRoot
New-Item -ItemType Directory -Force $Saida | Out-Null
$Saida = (Resolve-Path $Saida).Path
# O icone do exe, a partir do png do jogo.
Add-Type -AssemblyName System.Drawing
$png = [Drawing.Image]::FromFile((Join-Path $raiz 'assets\icon.png'))
$mini = New-Object Drawing.Bitmap $png, 256, 256
$dados = New-Object IO.MemoryStream; $mini.Save($dados, [Drawing.Imaging.ImageFormat]::Png)
$ico = New-Object IO.BinaryWriter ([IO.File]::Create((Join-Path $Saida 'icone.ico')))
$ico.Write([uint16]0); $ico.Write([uint16]1); $ico.Write([uint16]1); $ico.Write([byte[]](0, 0, 0, 0)); $ico.Write([uint16]1); $ico.Write([uint16]32)
$ico.Write([uint32]$dados.Length); $ico.Write([uint32]22); $ico.Write($dados.ToArray()); $ico.Close()
$mini.Save((Join-Path $Saida 'icon.png'), [Drawing.Imaging.ImageFormat]::Png); $png.Dispose()
# O fundo e arte do jogo e nao fica no codigo: sem o fundo.jpg (16:9), um liso.
$fundo = Join-Path $PSScriptRoot 'fundo.jpg'
if (-not (Test-Path $fundo)) {
    $fundo = Join-Path $Saida 'fundo.jpg'
    $liso = New-Object Drawing.Bitmap 64, 36; $g = [Drawing.Graphics]::FromImage($liso); $g.Clear([Drawing.Color]::FromArgb(70, 14, 16))
    $liso.Save($fundo, [Drawing.Imaging.ImageFormat]::Jpeg); $g.Dispose(); $liso.Dispose()
}
$comum = @('/nologo', '/platform:x64', '/optimize+', '/warn:4', '/utf8output', '/codepage:65001',
    "/win32manifest:$PSScriptRoot\app.manifest", "/win32icon:$Saida\icone.ico",
    "/resource:$PSScriptRoot\Janela.xaml,Janela.xaml", "/resource:$raiz\config\settings.template.ini,template.ini", "/resource:$Saida\icon.png,icon.png", "/resource:$fundo,fundo.jpg",
    '/reference:System.dll', '/reference:System.Core.dll', '/reference:System.Xaml.dll', '/reference:System.Windows.Forms.dll',
    "/reference:$wpf\WindowsBase.dll", "/reference:$wpf\PresentationCore.dll", "/reference:$wpf\PresentationFramework.dll",
    "$PSScriptRoot\Ini.cs", "$PSScriptRoot\Opcoes.cs", "$PSScriptRoot\Jogo.cs", "$PSScriptRoot\Controles.cs", "$PSScriptRoot\Ranking.cs", "$PSScriptRoot\Janela.cs")
& "$net\csc.exe" /target:winexe "/out:$Saida\GH2 Launcher.exe" @comum
if ($LASTEXITCODE) { throw 'nao compilou' }
& "$net\csc.exe" /target:exe "/out:$Saida\teste_launcher.exe" /main:GH2Launcher.Teste @comum "$PSScriptRoot\Teste.cs"
if ($LASTEXITCODE) { throw 'o teste nao compilou' }
