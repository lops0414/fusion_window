param(
    [string]$A,
    [string]$B,
    [string]$Out = 'D:\contribute\fusion_window\artifacts\m2\diff_p0.png',
    [int]$MaskLeft = 1330,
    [int]$MaskTop = 40,
    [int]$MaskRight = 2280,
    [int]$MaskBottom = 80,
    [int]$Mask2Left = -1,
    [int]$Mask2Top = -1,
    [int]$Mask2Right = -1,
    [int]$Mask2Bottom = -1,
    [int]$Ring = 0
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
public static class M2Diff {
    public static string Run(string pathA, string pathB, string outPath, int ml, int mt, int mr, int mb, int m2l, int m2t, int m2r, int m2b, int ring) {
        using (var a = new Bitmap(pathA)) using (var b = new Bitmap(pathB)) {
            if (a.Width != b.Width || a.Height != b.Height) return "SIZE_MISMATCH " + a.Width + "x" + a.Height + " vs " + b.Width + "x" + b.Height;
            int w = a.Width, h = a.Height;
            var ra = new Rectangle(0, 0, w, h);
            var da = a.LockBits(ra, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            var db = b.LockBits(ra, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            int stride = da.Stride;
            byte[] pa = new byte[stride * h];
            byte[] pb = new byte[stride * h];
            Marshal.Copy(da.Scan0, pa, 0, pa.Length);
            Marshal.Copy(db.Scan0, pb, 0, pb.Length);
            a.UnlockBits(da);
            b.UnlockBits(db);
            int diff = 0, diffMasked = 0, minX = w, minY = h, maxX = -1, maxY = -1;
            int[] rowDiff = new int[h];
            int[] colDiff = new int[w];
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int i = y * stride + x * 4;
                    int d = Math.Abs(pa[i] - pb[i]);
                    int g = Math.Abs(pa[i + 1] - pb[i + 1]);
                    int r = Math.Abs(pa[i + 2] - pb[i + 2]);
                    if (d < g) d = g;
                    if (d < r) d = r;
                    if (d > 24) {
                        diff++;
                        rowDiff[y]++;
                        colDiff[x]++;
                        if (x < minX) minX = x;
                        if (y < minY) minY = y;
                        if (x > maxX) maxX = x;
                        if (y > maxY) maxY = y;
                        bool masked = (x >= ml && x <= mr && y >= mt && y <= mb) || (m2l >= 0 && x >= m2l && x <= m2r && y >= m2t && y <= m2b) || (ring > 0 && (x < ring || x >= w - ring || y < ring || y >= h - ring));
                        if (!masked) diffMasked++;
                    }
                }
            }
            // 16-row bands: report only rows with differences (max 12 bands).
            var sb = new System.Text.StringBuilder();
            int band = 16;
            for (int y0 = 0; y0 < h; y0 += band) {
                int sum = 0;
                for (int y = y0; y < Math.Min(h, y0 + band); y++) sum += rowDiff[y];
                if (sum > 0) sb.Append("  band y=" + y0 + ".." + (y0 + band - 1) + " diff=" + sum + "\n");
            }
            using (var d = new Bitmap(w, h, PixelFormat.Format32bppArgb)) {
                var dd = d.LockBits(ra, ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
                byte[] pd = new byte[stride * h];
                for (int y = 0; y < h; y++) {
                    for (int x = 0; x < w; x++) {
                        int i = y * stride + x * 4;
                        int dv = Math.Max(Math.Abs(pa[i] - pb[i]), Math.Max(Math.Abs(pa[i + 1] - pb[i + 1]), Math.Abs(pa[i + 2] - pb[i + 2])));
                        byte v = dv > 24 ? (byte)255 : (byte)0;
                        pd[i] = (byte)0; pd[i + 1] = (byte)0; pd[i + 2] = v; pd[i + 3] = 255;
                    }
                }
                Marshal.Copy(pd, 0, dd.Scan0, pd.Length);
                d.UnlockBits(dd);
                d.Save(outPath, ImageFormat.Png);
            }
            long total = (long)w * h;
            return "diff=" + diff + " (" + (100.0 * diff / total).ToString("F4") + "%) maskedDiff=" + diffMasked +
                " bbox=(" + minX + "," + minY + ")-(" + maxX + "," + maxY + ")\n" + sb.ToString();
        }
    }
}
"@

Write-Output "A=$A"
Write-Output "B=$B"
Write-Output ([M2Diff]::Run($A, $B, $Out, $MaskLeft, $MaskTop, $MaskRight, $MaskBottom, $Mask2Left, $Mask2Top, $Mask2Right, $Mask2Bottom, $Ring))