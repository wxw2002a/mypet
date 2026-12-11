using System.Windows;
using System.Windows.Media.Imaging;

namespace LittleHippoDesktop;

internal sealed record Pose(BitmapSource Image, TimeSpan Duration);

internal sealed class PetArtwork
{
    public const int CellWidth = 192;
    public const int CellHeight = 208;

    public Pose[] Idle { get; }
    public Pose[] GreetAndRoll { get; }
    public Pose[] RubBelly { get; }
    public Pose[] RunLeft { get; }
    public Pose[] RunRight { get; }
    public Pose[] AllMoves { get; }

    public PetArtwork()
    {
        var atlas = LoadImage("PetAtlas.png", columns: 8, rows: 11);
        var bellyRubStrip = LoadImage("BellyRub.png", columns: 6, rows: 1);

        Idle = ReadRow(atlas, 0, [280, 110, 110, 140, 140, 320]);
        var gaitTiming = new[] { 105, 105, 105, 105, 105, 105, 105, 105 };
        RunRight = ReadRow(atlas, 1, gaitTiming);
        RunLeft = ReadRow(atlas, 2, gaitTiming);
        var greet = ReadRow(atlas, 3, [140, 160, 200, 160]);
        var jump = ReadRow(atlas, 4, [140, 140, 140, 140, 280]);
        var roll = ReadRow(atlas, 5, [140, 160, 170, 300, 170, 160, 160, 240]);
        var claspPaws = ReadRow(atlas, 6, [150, 150, 150, 150, 150, 260]);
        var tapPaws = ReadRow(atlas, 7, [120, 120, 120, 120, 120, 220]);
        var inspect = ReadRow(atlas, 8, [150, 150, 150, 150, 150, 280]);
        var lookTiming = Enumerable.Repeat(120, 8).ToArray();
        var lookAround = ReadRow(atlas, 9, lookTiming).Concat(ReadRow(atlas, 10, lookTiming));

        RubBelly = ReadRow(bellyRubStrip, 0, [140, 140, 180, 180, 140, 220]);
        GreetAndRoll = [.. greet, .. roll];
        AllMoves = [.. Idle, .. greet, .. roll, .. RubBelly, .. jump, .. RunRight, .. RunLeft,
            .. claspPaws, .. tapPaws, .. inspect, .. lookAround];
    }

    private static BitmapSource LoadImage(string name, int columns, int rows)
    {
        using var stream = typeof(PetArtwork).Assembly.GetManifestResourceStream(name)
            ?? throw new InvalidOperationException($"Missing embedded pet artwork: {name}.");
        var decoder = new PngBitmapDecoder(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        var image = decoder.Frames[0];
        if (image.PixelWidth != columns * CellWidth || image.PixelHeight != rows * CellHeight)
        {
            throw new InvalidOperationException($"Unexpected sprite dimensions for {name}.");
        }
        image.Freeze();
        return image;
    }

    private static Pose[] ReadRow(BitmapSource atlas, int row, int[] milliseconds)
    {
        var poses = new Pose[milliseconds.Length];
        for (var column = 0; column < poses.Length; column++)
        {
            var cell = new Int32Rect(column * CellWidth, row * CellHeight, CellWidth, CellHeight);
            var image = new CroppedBitmap(atlas, cell);
            image.Freeze();
            poses[column] = new Pose(image, TimeSpan.FromMilliseconds(milliseconds[column]));
        }
        return poses;
    }
}
