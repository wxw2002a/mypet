using System.Windows;

namespace LittleHippoDesktop;

internal sealed class BellyRubGesture
{
    private const double MinimumStroke = 9;
    private const long PauseLimitMilliseconds = 750;
    private double? _lastX;
    private long _lastMovement;
    private int _direction;
    private double _distance;
    private bool _hasStroke;

    public bool Move(Point position, long now)
    {
        // The belly sits below the muzzle and between the plush forepaws.
        var bellyX = (position.X - 96) / 33;
        var bellyY = (position.Y - 151) / 27;
        if (bellyX * bellyX + bellyY * bellyY > 1)
        {
            Reset();
            return false;
        }

        if (_lastX is null || now - _lastMovement > PauseLimitMilliseconds)
        {
            Reset();
            _lastX = position.X;
            _lastMovement = now;
            return false;
        }

        var delta = position.X - _lastX.Value;
        if (Math.Abs(delta) < 1.5)
        {
            return false;
        }

        _lastX = position.X;
        _lastMovement = now;
        var direction = Math.Sign(delta);
        if (direction != _direction)
        {
            _hasStroke |= _distance >= MinimumStroke;
            _distance = 0;
            _direction = direction;
        }
        _distance += Math.Abs(delta);

        if (!_hasStroke || _distance < MinimumStroke)
        {
            return false;
        }

        Reset();
        return true;
    }

    public void Reset()
    {
        _lastX = null;
        _lastMovement = 0;
        _direction = 0;
        _distance = 0;
        _hasStroke = false;
    }
}
