# Copyright (C) 2026 Suyash Jevaria
# SPDX-License-Identifier: GPL-3.0-only
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$sizes=16,20,24,32,40,48,64,96,128,256
$stream=[IO.MemoryStream]::new()
$writer=[IO.BinaryWriter]::new($stream)
$writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]$sizes.Count)
$next=6+16*$sizes.Count
foreach($size in $sizes){
    $bmp=[Drawing.Bitmap]::new($size,$size)
    $g=[Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode='AntiAlias'
    $g.ScaleTransform($size/256.0,$size/256.0)
    $tile=[Drawing.Drawing2D.GraphicsPath]::new()
    foreach($arc in @(@(4,4,180),@(148,4,270),@(148,148,0),@(4,148,90))){
        $tile.AddArc($arc[0],$arc[1],104,104,$arc[2],90)
    }
    $tile.CloseFigure()
    $grad=[Drawing.Drawing2D.LinearGradientBrush]::new([Drawing.Point]::new(28,0),[Drawing.Point]::new(208,256),[Drawing.Color]::FromArgb(255,165,45),[Drawing.Color]::FromArgb(239,63,17))
    $g.FillPath($grad,$tile)
    $ink=[Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(25,23,47))
    $g.TranslateTransform(128,128);$g.RotateTransform(45)
    $body=[Drawing.Drawing2D.GraphicsPath]::new()
    $body.AddBezier(0,-113,39,-81,46,-21,28,46)
    $body.AddLine(28,46,-28,46)
    $body.AddBezier(-28,46,-46,-21,-39,-81,0,-113)
    $body.CloseFigure()
    $wings=[Drawing.Point[]]@([Drawing.Point]::new(-64,69),[Drawing.Point]::new(-62,21),[Drawing.Point]::new(0,-33),[Drawing.Point]::new(62,21),[Drawing.Point]::new(64,69),[Drawing.Point]::new(0,38))
    $g.FillPolygon($ink,$wings)
    $g.FillPath([Drawing.Brushes]::White,$body)
    $g.FillEllipse($ink,-19,-53,38,38)
    $flame=[Drawing.Point[]]@([Drawing.Point]::new(0,117),[Drawing.Point]::new(-19,58),[Drawing.Point]::new(19,58))
    $g.FillPolygon([Drawing.Brushes]::LightYellow,$flame)
    $g.Dispose()
    if($size -eq 128){$bmp.Save((Join-Path $PSScriptRoot 'build/flight-icon.png'),[Drawing.Imaging.ImageFormat]::Png)}
    $png=[IO.MemoryStream]::new()
    $bmp.Save($png,[Drawing.Imaging.ImageFormat]::Png)
    $stream.Position=6+16*[array]::IndexOf($sizes,$size)
    $writer.Write([byte]($size%256));$writer.Write([byte]($size%256))
    $writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]32)
    $writer.Write([uint32]$png.Length);$writer.Write([uint32]$next)
    $stream.Position=$next;$writer.Write($png.ToArray());$next=$stream.Position
    $ink.Dispose();$tile.Dispose();$grad.Dispose();$body.Dispose();$bmp.Dispose();$png.Dispose()
}
[IO.File]::WriteAllBytes((Join-Path $PSScriptRoot 'FlightLab.ico'),$stream.ToArray())
$writer.Dispose();$stream.Dispose()
