# Makes docs\manual\images\*.png from the screenshots that tapecut_uitest saves.
#   build-arm64\tapecut_uitest.exe <dir> ja dark ; build-arm64\tapecut_uitest.exe <dir> en dark
#   pwsh scripts\manual-images.ps1 <dir>
# The test hides the user name in paths; the images are checked by eye before they are committed.
param([Parameter(Mandatory)][string]$Shots)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$out = Join-Path (Split-Path -Parent $PSScriptRoot) 'docs\manual\images'
New-Item -ItemType Directory -Force $out | Out-Null

function Save-Image([System.Drawing.Image]$img, [System.Drawing.Rectangle]$src, [string]$path, [int]$maxW = 1400, [scriptblock]$draw = $null) {
    $w = [Math]::Min($maxW, $src.Width); $h = [int]($src.Height * $w / $src.Width)
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'; $g.SmoothingMode = 'AntiAlias'
    $g.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, $w, $h), $src, [System.Drawing.GraphicsUnit]::Pixel)
    if ($draw) { & $draw $g $w $h }
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
}

# Numbered marks on the main window: fractions of the width and height.
$marks = @(
    @(1, 0.375, 0.017), # menu bar
    @(2, 0.681, 0.056), # toolbar
    @(3, 0.409, 0.111), # playback bar (with the zoom buttons)
    @(4, 0.500, 0.199), # overview
    @(5, 0.420, 0.370), # waveform with markers
    @(6, 0.550, 0.700), # effects and presets
    @(7, 0.985, 0.450), # meters
    @(8, 0.300, 0.986), # status bar
    @(9, 0.090, 0.450)  # markers and media
)
foreach ($lang in 'ja', 'en') {
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "main-meters-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle 0, 0, $img.Width, $img.Height) (Join-Path $out "main_$lang.png") 1400 {
        param($g, $w, $h)
        $r = 17
        $font = New-Object System.Drawing.Font 'Segoe UI', 15, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
        $fill = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 255, 196, 0))
        $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 20, 26, 34)), 2.5
        $sf = New-Object System.Drawing.StringFormat; $sf.Alignment = 'Center'; $sf.LineAlignment = 'Center'
        foreach ($m in $marks) {
            $x = [float]($m[1] * $w); if ($m[0] -eq 2 -and $lang -eq 'en') { $x += 6 } # the English texts are longer
            $y = [Math]::Min([float]($m[2] * $h), $h - $r - 1)
            $g.FillEllipse($fill, $x - $r, $y - $r, 2 * $r, 2 * $r)
            $g.DrawEllipse($pen, $x - $r, $y - $r, 2 * $r, 2 * $r)
            $g.DrawString([string]$m[0], $font, [System.Drawing.Brushes]::Black, (New-Object System.Drawing.RectangleF ($x - $r), ($y - $r + 1), (2 * $r), (2 * $r)), $sf)
        }
    }
    $img.Dispose()

    # Effect pages: only the panel and its note (the rest is empty)
    $names = @('channels', 'noise', 'gate', 'eq', 'deesser', 'comp', 'limiter')
    for ($i = 0; $i -lt $names.Count; $i++) {
        $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "fx$i-$lang-dark.png"))
        $keep = switch ($names[$i]) { 'eq' { 1.0 } 'channels' { 0.92 } 'deesser' { 0.68 } 'comp' { 0.68 } default { 0.60 } }
        Save-Image $img (New-Object System.Drawing.Rectangle 0, 0, $img.Width, ([int]($img.Height * $keep))) (Join-Path $out "fx_$($names[$i])_$lang.png")
        $img.Dispose()
    }
    foreach ($pair in @(@("dlg-new", "new"), @("dlg-import", "import"), @("dlg-export", "export"), @("dlg-settings", "settings"), @("help", "help"), @("meter2ch", "meters"), @("meter-narrow2ch", "meters_narrow"), @("dlg-normalize", "normalize"), @("dlg-declick", "declick"), @("dlg-timeshift", "timeshift"), @("dlg-restore", "restore"), @("dlg-units", "units"), @("dlg-preset", "preset"), @("dlg-memo", "memo"), @("dlg-tone", "tone"), @("blocks", "blocks"))) {
        $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "$($pair[0])-$lang-dark.png"))
        Save-Image $img (New-Object System.Drawing.Rectangle 0, 0, $img.Width, $img.Height) (Join-Path $out "$($pair[1])_$lang.png")
        $img.Dispose()
    }
    # Momentary peaks: the same place before and after, one above the other
    foreach ($kind in "click", "hit") {
        $a = [System.Drawing.Image]::FromFile((Join-Path $Shots "$kind-before-$lang-dark.png"))
        $b = [System.Drawing.Image]::FromFile((Join-Path $Shots "$kind-after-$lang-dark.png"))
        $both = New-Object System.Drawing.Bitmap $a.Width, ($a.Height + $b.Height + 12)
        $bg = [System.Drawing.Graphics]::FromImage($both)
        $bg.Clear([System.Drawing.Color]::White)
        $bg.DrawImage($a, 0, 0, $a.Width, $a.Height); $bg.DrawImage($b, 0, ($a.Height + 12), $b.Width, $b.Height)
        $bg.Dispose()
        Save-Image $both (New-Object System.Drawing.Rectangle 0, 0, $both.Width, $both.Height) (Join-Path $out "${kind}_$lang.png")
        $both.Dispose(); $a.Dispose(); $b.Dispose()
    }
    # Vertical zoom: the playback bar and the waveform only
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "vzoom-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle 0, ([int]($img.Height * 0.07)), ([int]($img.Width * 0.800)), ([int]($img.Height * 0.46))) (Join-Path $out "vzoom_$lang.png")
    $img.Dispose()
    # Blocks: overview and waveform
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "blocks-main-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle ([int]($img.Width * 0.2015)), ([int]($img.Height * 0.14)), ([int]($img.Width * 0.5975)), ([int]($img.Height * 0.272))) (Join-Path $out "blocks_wave_$lang.png")
    $img.Dispose()
    # Put into a range after the end
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "fit-plus-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle ([int]($img.Width * 0.2015)), ([int]($img.Height * 0.14)), ([int]($img.Width * 0.5975)), ([int]($img.Height * 0.272))) (Join-Path $out "fit_plus_$lang.png")
    $img.Dispose()
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "blocks-drag-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle ([int]($img.Width * 0.2015)), ([int]($img.Height * 0.14)), ([int]($img.Width * 0.5975)), ([int]($img.Height * 0.272))) (Join-Path $out "blocks_move_$lang.png")
    $img.Dispose()
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "tools-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle ([int]($img.Width * 0.174)), ([int]($img.Height * 0.14)), ([int]($img.Width * 0.625)), ([int]($img.Height * 0.41))) (Join-Path $out "tools_$lang.png")
    $img.Dispose()
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "decks-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle ([int]($img.Width * 0.2015)), ([int]($img.Height * 0.14)), ([int]($img.Width * 0.5975)), ([int]($img.Height * 0.74))) (Join-Path $out "decks_$lang.png")
    $img.Dispose()
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "master-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle ([int]($img.Width * 0.2015)), ([int]($img.Height * 0.14)), ([int]($img.Width * 0.5975)), ([int]($img.Height * 0.395))) (Join-Path $out "automation_$lang.png")
    $img.Dispose()
    # Side panel: the marker list (its top part) and the media explorer
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "markers-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle 0, 0, $img.Width, ([int]($img.Height * 0.30))) (Join-Path $out "markers_$lang.png")
    $img.Dispose()
    $img = [System.Drawing.Image]::FromFile((Join-Path $Shots "media-$lang-dark.png"))
    Save-Image $img (New-Object System.Drawing.Rectangle 0, 0, $img.Width, $img.Height) (Join-Path $out "media_$lang.png")
    $img.Dispose()
}
Get-ChildItem $out | ForEach-Object { '{0,-24} {1,8}' -f $_.Name, $_.Length }
