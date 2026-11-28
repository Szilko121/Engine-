$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$export = Join-Path $PSScriptRoot 'HornbeamExport'
$textures = Join-Path $root 'Projects/My Project/Assets/ElectricDreams/Hornbeam/Textures'
$output = Join-Path $root 'assets/BMWSunset/HornbeamSurface4K.bgra'
$temp = $output + '.tmp'

$required = @(
    @('T_EuropeanHornbeam_TwoSided_Summer_Albedo.png','T_EuropeanHornbeam_TwoSided_Summer_Normal.png','T_EuropeanHornbeam_TwoSided_Summer_Mask.png'),
    @('T_EuropeanHornbeam_Tileable_Albedo.png','T_EuropeanHornbeam_Tileable_Normal.png','T_EuropeanHornbeam_Tileable_Mask.png'),
    @('T_EuropeanHornbeam_Trunk_01_Albedo.png','T_EuropeanHornbeam_Trunk_01_Normal.png','T_EuropeanHornbeam_Trunk_01_Mask.png'),
    @('T_EuropeanHornbeam_Decoration_Albedo.png','T_EuropeanHornbeam_Decoration_Normal.png','T_EuropeanHornbeam_Decoration_Mask.png')
)
foreach ($slot in $required) {
    foreach ($name in $slot) {
        $path = Join-Path $export $name
        if (-not (Test-Path -LiteralPath $path)) { throw "Missing exported source texture: $path" }
    }
}
New-Item -ItemType Directory -Force -Path $textures | Out-Null
Get-ChildItem -LiteralPath $export -Filter 'T_EuropeanHornbeam_*.png' -File | Copy-Item -Destination $textures -Force

$drawingAssembly = [System.Drawing.Bitmap].Assembly.Location
$rectAssembly = [System.Drawing.Rectangle].Assembly.Location
$gdiAssembly = Join-Path $PSHOME 'System.Private.Windows.GdiPlus.dll'
$gdiCoreAssembly = Join-Path $PSHOME 'System.Private.Windows.Core.dll'
$source = @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;

public static class HornbeamTexturePack4K
{
    private const int Size = 4096;
    private const byte AlphaThreshold = 85;

    private static byte[] LoadPixels(string path)
    {
        using (Bitmap source = new Bitmap(path))
        using (Bitmap image = new Bitmap(Size, Size, PixelFormat.Format32bppArgb))
        {
            if (source.Width != Size || source.Height != Size)
                throw new InvalidDataException(path + " must be 4096x4096.");
            using (Graphics graphics = Graphics.FromImage(image))
            {
                graphics.CompositingMode = System.Drawing.Drawing2D.CompositingMode.SourceCopy;
                graphics.DrawImage(source, new Rectangle(0, 0, Size, Size), 0, 0, Size, Size, GraphicsUnit.Pixel);
            }
            Rectangle bounds = new Rectangle(0, 0, Size, Size);
            BitmapData data = image.LockBits(bounds, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            try
            {
                byte[] pixels = new byte[Size * Size * 4];
                for (int y = 0; y < Size; ++y)
                    Marshal.Copy(IntPtr.Add(data.Scan0, y * data.Stride), pixels, y * Size * 4, Size * 4);
                return pixels;
            }
            finally { image.UnlockBits(data); }
        }
    }

    private static float ToLinear(byte value)
    {
        float s = value / 255.0f;
        return s <= 0.04045f ? s / 12.92f : (float)Math.Pow((s + 0.055f) / 1.055f, 2.4f);
    }

    private static byte ToSrgb(float value)
    {
        value = Math.Max(0.0f, Math.Min(1.0f, value));
        float s = value <= 0.0031308f ? value * 12.92f : 1.055f * (float)Math.Pow(value, 1.0 / 2.4) - 0.055f;
        return (byte)Math.Max(0, Math.Min(255, (int)Math.Round(s * 255.0f)));
    }

    private static int PreserveCoverage(byte[] pixels, int size, float coverage)
    {
        int count = (int)Math.Round(coverage * size * size);
        int lo = -255, hi = 255;
        while (lo < hi)
        {
            int mid = lo + (hi - lo) / 2;
            int found = 0;
            for (int i = 2; i < pixels.Length; i += 4)
            {
                int red = Math.Max(0, Math.Min(255, pixels[i] + mid));
                if (red >= AlphaThreshold) ++found;
            }
            if (found < count) lo = mid + 1; else hi = mid;
        }
        for (int i = 2; i < pixels.Length; i += 4)
            pixels[i] = (byte)Math.Max(0, Math.Min(255, pixels[i] + lo));
        return lo;
    }

    private static float MeasureCoverage(byte[] pixels)
    {
        long count = 0;
        for (int i = 2; i < pixels.Length; i += 4) if (pixels[i] >= AlphaThreshold) ++count;
        return (float)count / (pixels.Length / 4);
    }

    private static byte[] Reduce(byte[] src, int size, int kind, float maskCoverage)
    {
        int half = size >> 1;
        byte[] dst = new byte[half * half * 4];
        for (int y = 0; y < half; ++y)
        {
            int row0 = (y * 2) * size * 4;
            int row1 = row0 + size * 4;
            int outRow = y * half * 4;
            for (int x = 0; x < half; ++x)
            {
                int a = row0 + x * 8;
                int b = a + 4;
                int c = row1 + x * 8;
                int d = c + 4;
                int o = outRow + x * 4;
                for (int channel = 0; channel < 4; ++channel)
                {
                    float sum;
                    if (kind == 0 && channel < 3)
                    {
                        sum = ToLinear(src[a + channel]) + ToLinear(src[b + channel]) +
                              ToLinear(src[c + channel]) + ToLinear(src[d + channel]);
                        dst[o + channel] = ToSrgb(sum * 0.25f);
                    }
                    else
                    {
                        sum = src[a + channel] + src[b + channel] + src[c + channel] + src[d + channel];
                        dst[o + channel] = (byte)((int)(sum * 0.25f + 0.5f));
                    }
                }
                if (kind == 1)
                {
                    float nx = ((src[a + 2] + src[b + 2] + src[c + 2] + src[d + 2]) * 0.25f - 127.5f) / 127.5f;
                    float ny = ((src[a + 1] + src[b + 1] + src[c + 1] + src[d + 1]) * 0.25f - 127.5f) / 127.5f;
                    float nz = ((src[a] + src[b] + src[c] + src[d]) * 0.25f - 127.5f) / 127.5f;
                    float length = (float)Math.Sqrt(nx * nx + ny * ny + nz * nz);
                    if (length > 1.0e-5f) { nx /= length; ny /= length; nz /= length; }
                    dst[o + 2] = (byte)Math.Max(0, Math.Min(255, (int)Math.Round((nx * 0.5f + 0.5f) * 255.0f)));
                    dst[o + 1] = (byte)Math.Max(0, Math.Min(255, (int)Math.Round((ny * 0.5f + 0.5f) * 255.0f)));
                    dst[o] = (byte)Math.Max(0, Math.Min(255, (int)Math.Round((nz * 0.5f + 0.5f) * 255.0f)));
                }
            }
        }
        if (kind == 2) PreserveCoverage(dst, half, maskCoverage);
        return dst;
    }

    private static long MapRawBytes(int size) { return 4L * (((4L * size * size) - 1L) / 3L); }
    private static long MapBytes(int size) { return (MapRawBytes(size) + 15L) & ~15L; }

    public static void Pack(string sourceDir, string outputFile, string[][] slots)
    {
        string temp = outputFile + ".tmp";
        if (File.Exists(temp)) File.Delete(temp);
        using (FileStream output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1024 * 1024, FileOptions.SequentialScan))
        {
            for (int slot = 0; slot < slots.Length; ++slot)
            {
                for (int map = 0; map < 3; ++map)
                {
                    int kind = map == 0 ? 0 : map == 1 ? 1 : 2;
                    byte[] pixels = LoadPixels(Path.Combine(sourceDir, slots[slot][map]));
                    float coverage = kind == 2 ? MeasureCoverage(pixels) : 0.0f;
                    int size = Size;
                    long mapStart = output.Position;
                    while (true)
                    {
                        output.Write(pixels, 0, pixels.Length);
                        if (size == 1) break;
                        pixels = Reduce(pixels, size, kind, coverage);
                        size >>= 1;
                    }
                    if (output.Position - mapStart != MapRawBytes(Size))
                        throw new InvalidDataException("Generated an incorrect mip-chain size for " + slots[slot][map]);
                    int padding = (int)(MapBytes(Size) - MapRawBytes(Size));
                    if (padding > 0) output.Write(new byte[padding], 0, padding);
                }
            }
            output.Flush(true);
        }
        if (File.Exists(outputFile)) File.Delete(outputFile);
        File.Move(temp, outputFile);
    }
}
'@

Add-Type -TypeDefinition $source -ReferencedAssemblies @($drawingAssembly, $rectAssembly, $gdiAssembly, $gdiCoreAssembly) -ErrorAction Stop
[string[][]]$slotMaps = $required
[HornbeamTexturePack4K]::Pack($export, $output, $slotMaps)
"Wrote $output ($((Get-Item -LiteralPath $output).Length) bytes) and copied source-resolution PNG maps into $textures"
