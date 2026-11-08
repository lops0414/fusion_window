param(
    [string]$Before,
    [string]$After,
    [string]$DynBox = ''   # "l,t,r,b" optional
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public static class RegionDiff {
    public static string Run(string pa, string pb, int dl, int dt, int dr, int db) {
        using (var a = new Bitmap(pa)) using (var b = new Bitmap(pb)) {
            if (a.Width != b.Width || a.Height != b.Height) return "SIZE";
            int w = a.Width, h = a.Height;
            var ra = new Rectangle(0,0,w,h);
            var da = a.LockBits(ra, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            var db2 = b.LockBits(ra, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            int stride = da.Stride;
            byte[] x = new byte[stride*h]; byte[] y = new byte[stride*h];
            Marshal.Copy(da.Scan0, x, 0, x.Length); Marshal.Copy(db2.Scan0, y, 0, y.Length);
            a.UnlockBits(da); b.UnlockBits(db2);
            long shell=0, overlay=0, scroll=0, left=0, header=0, content=0, code=0, dyn=0, rest=0;
            for (int yy=0; yy<h; yy++) {
                for (int xx=0; xx<w; xx++) {
                    int i = yy*stride + xx*4;
                    int d = Math.Abs(x[i]-y[i]);
                    int g = Math.Abs(x[i+1]-y[i+1]);
                    int r = Math.Abs(x[i+2]-y[i+2]);
                    if (d<g) d=g; if (d<r) d=r;
                    if (d<=24) continue;
                    bool isShell = xx<8 || xx>=w-8 || yy<8 || yy>=h-8;
                    bool isOverlay = xx>=1280 && xx<=2295 && yy>=0 && yy<=60;
                    bool isScroll = xx>=2200 && yy>60;
                    bool isDyn = dl>=0 && xx>=dl && xx<=dr && yy>=dt && yy<=db;
                    bool isLeft = xx<660 && yy>=8 && yy<h-8;
                    bool isHeader = xx>=660 && xx<2200 && yy>=60 && yy<200;
                    bool isContent = xx>=660 && xx<2200 && yy>=200 && yy<1290;
                    bool isCode = xx>=660 && xx<2200 && yy>=1290 && yy<h-8;
                    if (isShell) shell++;
                    else if (isOverlay) overlay++;
                    else if (isScroll) scroll++;
                    else if (isDyn) dyn++;
                    else if (isLeft) left++;
                    else if (isHeader) header++;
                    else if (isContent) content++;
                    else if (isCode) code++;
                    else rest++;
                }
            }
            return "shell="+shell+" overlay="+overlay+" scroll="+scroll+" dyn="+dyn+" left="+left+" header="+header+" content="+content+" code="+code+" rest="+rest;
        }
    }
}
"@
$dl=-1;$dt=-1;$dr=-1;$db=-1
if ($DynBox -ne 'none') { $v = $DynBox.Split(','); $dl=[int]$v[0]; $dt=[int]$v[1]; $dr=[int]$v[2]; $db=[int]$v[3] }
([RegionDiff]::Run($Before, $After, $dl, $dt, $dr, $db))
