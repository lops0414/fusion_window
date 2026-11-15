param(
    [Parameter(Mandatory=$true)][string]$A,
    [Parameter(Mandatory=$true)][string]$B,
    [string]$Out = '',
    [string]$Mask = ''
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
public class IDiff {
  public static int[] Run(string aPath, string bPath, string outPath, string mask) {
    using (Bitmap a = new Bitmap(aPath))
    using (Bitmap b = new Bitmap(bPath)) {
      int w = Math.Min(a.Width, b.Width), h = Math.Min(a.Height, b.Height);
      int mx0 = 0, my0 = 0, mx1 = -1, my1 = -1;
      if (!string.IsNullOrEmpty(mask)) {
        var p = mask.Split(',');
        mx0 = int.Parse(p[0]); my0 = int.Parse(p[1]);
        mx1 = mx0 + int.Parse(p[2]) - 1; my1 = my0 + int.Parse(p[3]) - 1;
      }
      int count = 0, minX = int.MaxValue, minY = int.MaxValue, maxX = -1, maxY = -1;
      using (Bitmap d = new Bitmap(w, h))
      using (Graphics g = Graphics.FromImage(d)) {
        g.Clear(Color.FromArgb(255, 245, 245, 245));
        for (int y = 0; y < h; ++y) {
          for (int x = 0; x < w; ++x) {
            if (x >= mx0 && x <= mx1 && y >= my0 && y <= my1) continue;
            Color p = a.GetPixel(x, y), q = b.GetPixel(x, y);
            if (p.ToArgb() != q.ToArgb()) {
              d.SetPixel(x, y, Color.Red);
              ++count;
              if (x < minX) minX = x;
              if (y < minY) minY = y;
              if (x > maxX) maxX = x;
              if (y > maxY) maxY = y;
            }
          }
        }
        if (!string.IsNullOrEmpty(outPath)) { d.Save(outPath, System.Drawing.Imaging.ImageFormat.Png); }
      }
      if (count == 0) { minX = 0; minY = 0; maxX = 0; maxY = 0; }
      return new int[] { count, minX, minY, maxX, maxY };
    }
  }
}
"@
$r = [IDiff]::Run($A, $B, $Out, $Mask)
Write-Output ("diff count=" + $r[0] + " bbox=(" + $r[1] + "," + $r[2] + ")-(" + $r[3] + "," + $r[4] + ")")
if ($r[0] -eq 0) { exit 0 } else { exit 2 }
