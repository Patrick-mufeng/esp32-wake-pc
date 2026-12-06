using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Windows.Forms;

// 自绘 UI 控件集合
//
// 为什么不用原生控件：WinForms 的 Button/ProgressBar 是系统主题绘制，
// 改 BackColor 也摆脱不了方角、灰色边框、按下时的系统高亮。要做圆角、
// 渐变、平滑动画这些效果，只能自己重写 OnPaint。
//
// 约定：
//   * 所有控件都支持 DoubleBuffered，避免闪烁
//   * 颜色集中定义在 Theme 里，改配色只改一处
//   * 不使用外部图片/字体资源（跟 ESP32 那套页面同样的自包含原则）

internal static class Theme
{
    // 夜空底 —— 和网页简单视图的配色保持一致
    public static readonly Color Bg          = Color.FromArgb(16, 19, 27);
    public static readonly Color BgElevated  = Color.FromArgb(24, 28, 38);
    public static readonly Color Card        = Color.FromArgb(30, 35, 47);
    public static readonly Color CardHover   = Color.FromArgb(38, 44, 58);
    public static readonly Color Line        = Color.FromArgb(44, 51, 66);

    public static readonly Color Text        = Color.FromArgb(233, 238, 246);
    public static readonly Color TextDim     = Color.FromArgb(138, 147, 164);
    public static readonly Color TextFaint   = Color.FromArgb(92, 101, 118);

    // 主色（跟网页的月蓝/星光一致）
    public static readonly Color Accent      = Color.FromArgb(91, 140, 255);
    public static readonly Color AccentLight = Color.FromArgb(143, 176, 255);
    public static readonly Color AccentDark  = Color.FromArgb(58, 96, 200);

    public static readonly Color Ok          = Color.FromArgb(53, 199, 122);
    public static readonly Color Warn        = Color.FromArgb(240, 168, 60);
    public static readonly Color Danger      = Color.FromArgb(230, 90, 90);

    public static Font F(float size, FontStyle style = FontStyle.Regular)
    {
        return new Font("Microsoft YaHei UI", size, style, GraphicsUnit.Point);
    }

    public static Font Mono(float size, FontStyle style = FontStyle.Regular)
    {
        return new Font("Consolas", size, style, GraphicsUnit.Point);
    }
}

// ---------------------------------------------------------------- 圆角按钮
internal class RoundButton : Control
{
    private bool _hover;
    private bool _down;
    private bool _primary;
    private int _radius = 10;

    public bool Primary
    {
        get { return _primary; }
        set { _primary = value; Invalidate(); }
    }

    public int Radius
    {
        get { return _radius; }
        set { _radius = value; Invalidate(); }
    }

    public RoundButton()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint |
                 ControlStyles.UserPaint |
                 ControlStyles.OptimizedDoubleBuffer |
                 ControlStyles.ResizeRedraw |
                 ControlStyles.SupportsTransparentBackColor, true);
        BackColor = Color.Transparent;
        Cursor = Cursors.Hand;
        Font = Theme.F(9.5f);
        ForeColor = Theme.Text;
        TabStop = true;
    }

    protected override void OnMouseEnter(EventArgs e) { _hover = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { _hover = false; _down = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnMouseDown(MouseEventArgs e) { _down = true; Invalidate(); base.OnMouseDown(e); }
    protected override void OnMouseUp(MouseEventArgs e) { _down = false; Invalidate(); base.OnMouseUp(e); }
    protected override void OnEnabledChanged(EventArgs e) { Invalidate(); base.OnEnabledChanged(e); }

    protected override void OnPaint(PaintEventArgs e)
    {
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

        Rectangle r = new Rectangle(0, 0, Width - 1, Height - 1);

        using (GraphicsPath path = Rounded(r, _radius))
        {
            if (_primary)
            {
                // 主按钮：从上到下的蓝色渐变 + 按下时整体压暗
                Color top = _down ? Theme.AccentDark : Theme.AccentLight;
                Color bot = _down ? Theme.AccentDark : Theme.Accent;
                if (!Enabled) { top = bot = Color.FromArgb(52, 58, 72); }

                using (var br = new LinearGradientBrush(new Rectangle(0, 0, Width, Height + 1),
                                                        top, bot, LinearGradientMode.Vertical))
                {
                    g.FillPath(br, path);
                }
                if (_hover && Enabled)
                {
                    using (var hl = new SolidBrush(Color.FromArgb(26, 255, 255, 255)))
                        g.FillPath(hl, path);
                }
                // 顶部一道高光，让按钮有点厚度
                using (var pen = new Pen(Color.FromArgb(48, 255, 255, 255)))
                    g.DrawArc(pen, new Rectangle(2, 2, Width - 5, Height - 5), 200, 140);
            }
            else
            {
                using (var br = new SolidBrush(_hover ? Theme.CardHover : Theme.Card))
                    g.FillPath(br, path);
                using (var pen = new Pen(_hover ? Color.FromArgb(62, 72, 92) : Theme.Line))
                    g.DrawPath(pen, path);
            }
        }

        TextRenderer.DrawText(g, Text, Font, ClientRectangle,
            Enabled ? ForeColor : Theme.TextFaint,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter |
            TextFormatFlags.EndEllipsis);
    }

    public static GraphicsPath Rounded(Rectangle r, int radius)
    {
        var path = new GraphicsPath();
        if (radius <= 0) { path.AddRectangle(r); return path; }
        int d = radius * 2;
        if (d > r.Width) d = r.Width;
        if (d > r.Height) d = r.Height;
        path.AddArc(r.X, r.Y, d, d, 180, 90);
        path.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
        path.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }
}

// ---------------------------------------------------------------- 胶囊选择器
// 一排可横向滚动的分钟数胶囊，选中项有描边和填充
internal class PillSelector : Control
{
    private int[] _values;
    private int _selected;
    private int _hoverIndex = -1;

    public event EventHandler SelectedValueChanged;

    public PillSelector()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint |
                 ControlStyles.UserPaint |
                 ControlStyles.OptimizedDoubleBuffer |
                 ControlStyles.ResizeRedraw |
                 ControlStyles.SupportsTransparentBackColor, true);
        BackColor = Color.Transparent;
        Font = Theme.F(9.5f);
        Cursor = Cursors.Hand;
        _values = new int[] { 5, 10, 15, 30, 60 };
    }

    public int[] Values
    {
        get { return _values; }
        set
        {
            _values = value ?? new int[0];
            if (_selected >= _values.Length) _selected = 0;
            Invalidate();
        }
    }

    public int SelectedValue
    {
        get { return (_values != null && _selected < _values.Length) ? _values[_selected] : 0; }
        set
        {
            if (_values == null) return;
            for (int i = 0; i < _values.Length; i++)
            {
                if (_values[i] == value) { SelectedIndex = i; return; }
            }
        }
    }

    public int SelectedIndex
    {
        get { return _selected; }
        set
        {
            if (_values == null || value < 0 || value >= _values.Length) return;
            if (_selected == value) return;
            _selected = value;
            Invalidate();
            if (SelectedValueChanged != null) SelectedValueChanged(this, EventArgs.Empty);
        }
    }

    // 每个胶囊的宽度：按内容长度自适应，并留出描边的余量
    private int PillWidth(string s)
    {
        Size sz = TextRenderer.MeasureText(s, Font);
        return sz.Width + 22;
    }

    private int TotalWidth()
    {
        if (_values == null || _values.Length == 0) return 0;
        int w = 0;
        for (int i = 0; i < _values.Length; i++)
            w += PillWidth(_values[i] + " 分") + 6;
        return w - 6;
    }

    // 窄了就自动缩小间距和左右留白，保证最右边的胶囊不会被裁掉
    protected override void OnPaint(PaintEventArgs e)
    {
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

        if (_values == null || _values.Length == 0) return;

        int gap = CurrentGap();
        int h = Math.Min(Height - 2, 34);
        int y = (Height - h) / 2;
        int cx = 0;

        for (int i = 0; i < _values.Length; i++)
        {
            string label = _values[i] + " 分";
            int w = PillWidth(label);
            var rect = new Rectangle(cx, y, w, h);

            bool isSel = (i == _selected);
            using (GraphicsPath path = RoundButton.Rounded(rect, h / 2))
            {
                if (isSel)
                {
                    using (var br = new LinearGradientBrush(
                        new Rectangle(rect.X, rect.Y, rect.Width, rect.Height + 1),
                        Theme.Accent, Theme.AccentDark, LinearGradientMode.Vertical))
                        g.FillPath(br, path);
                }
                else
                {
                    using (var br = new SolidBrush(i == _hoverIndex ? Theme.CardHover : Theme.Card))
                        g.FillPath(br, path);
                    using (var pen = new Pen(Theme.Line))
                        g.DrawPath(pen, path);
                }
            }

            TextRenderer.DrawText(g, label, Font, rect,
                isSel ? Color.White : Theme.TextDim,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);

            cx += w + gap;
        }
    }

    // 当前应该用的间距：放不下就自动压缩
    private int CurrentGap()
    {
        if (_values == null || _values.Length == 0) return 8;
        int gap = 8;
        while (gap > 3)
        {
            int total = 0;
            for (int i = 0; i < _values.Length; i++) total += PillWidth(_values[i] + " 分") + gap;
            total -= gap;
            if (total <= Width) break;
            gap--;
        }
        return gap;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        int idx = HitTest(e.X);
        if (idx != _hoverIndex) { _hoverIndex = idx; Invalidate(); }
        base.OnMouseMove(e);
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        _hoverIndex = -1; Invalidate(); base.OnMouseLeave(e);
    }

    protected override void OnMouseClick(MouseEventArgs e)
    {
        int idx = HitTest(e.X);
        if (idx >= 0) SelectedIndex = idx;
        base.OnMouseClick(e);
    }

    private int HitTest(int x)
    {
        if (_values == null) return -1;
        int gap = CurrentGap();
        int cx = 0;
        for (int i = 0; i < _values.Length; i++)
        {
            int w = PillWidth(_values[i] + " 分");
            if (x >= cx && x < cx + w) return i;
            cx += w + gap;
        }
        return -1;
    }
}

// ---------------------------------------------------------------- 数字步进器
// 替代原生 NumericUpDown —— 原生的上下箭头是系统绘制，在深色背景上
// 又白又方，非常突兀。这里自己画一个「−  20  ＋」的胶囊。
internal class NumberStepper : Control
{
    private int _value = 20;
    private int _min = 1;
    private int _max = 1440;
    private int _hoverPart;   // 0=无, 1=减号, 2=加号

    public event EventHandler ValueChanged;

    public NumberStepper()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint |
                 ControlStyles.UserPaint |
                 ControlStyles.OptimizedDoubleBuffer |
                 ControlStyles.ResizeRedraw |
                 ControlStyles.SupportsTransparentBackColor, true);
        BackColor = Color.Transparent;
        Font = Theme.Mono(12f);
        Height = 32;
        Cursor = Cursors.Hand;
    }

    public int Value
    {
        get { return _value; }
        set
        {
            int v = value;
            if (v < _min) v = _min;
            if (v > _max) v = _max;
            if (v == _value) return;
            _value = v;
            Invalidate();
            if (ValueChanged != null) ValueChanged(this, EventArgs.Empty);
        }
    }

    public int Minimum { get { return _min; } set { _min = value; Value = _value; } }
    public int Maximum { get { return _max; } set { _max = value; Value = _value; } }

    private Rectangle MinusRect { get { return new Rectangle(0, 0, 30, Height); } }
    private Rectangle PlusRect  { get { return new Rectangle(Width - 30, 0, 30, Height); } }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        int part = MinusRect.Contains(e.Location) ? 1
                 : PlusRect.Contains(e.Location) ? 2 : 0;
        if (part != _hoverPart) { _hoverPart = part; Invalidate(); }
        base.OnMouseMove(e);
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        _hoverPart = 0; Invalidate(); base.OnMouseLeave(e);
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        if (MinusRect.Contains(e.Location)) Value = _value - 1;
        else if (PlusRect.Contains(e.Location)) Value = _value + 1;
        base.OnMouseDown(e);
    }

    protected override void OnMouseWheel(MouseEventArgs e)
    {
        Value = _value + (e.Delta > 0 ? 1 : -1);
        base.OnMouseWheel(e);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

        var body = new Rectangle(0, 0, Width - 1, Height - 1);
        using (GraphicsPath path = RoundButton.Rounded(body, Height / 2))
        {
            using (var br = new SolidBrush(Theme.Card))
                g.FillPath(br, path);
            using (var pen = new Pen(Theme.Line))
                g.DrawPath(pen, path);
        }

        // − 和 ＋
        using (var f = Theme.F(12f, FontStyle.Bold))
        {
            TextRenderer.DrawText(g, "−", f, MinusRect,
                _hoverPart == 1 ? Theme.AccentLight : Theme.TextDim,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
            TextRenderer.DrawText(g, "+", f, PlusRect,
                _hoverPart == 2 ? Theme.AccentLight : Theme.TextDim,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        }

        // 数值
        var mid = new Rectangle(30, 0, Width - 60, Height);
        TextRenderer.DrawText(g, _value.ToString(), Font, mid, Theme.Text,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
    }
}

// ---------------------------------------------------------------- 环形进度
// 倒计时用：外圈是一条逐渐走完的圆弧，中间是剩余时间
internal class RingGauge : Control
{
    private double _progress;   // 0..1
    private string _text = "0:00";
    private string _caption = "";

    public RingGauge()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint |
                 ControlStyles.UserPaint |
                 ControlStyles.OptimizedDoubleBuffer |
                 ControlStyles.ResizeRedraw |
                 ControlStyles.SupportsTransparentBackColor, true);
        BackColor = Color.Transparent;
    }

    public double Progress
    {
        get { return _progress; }
        set
        {
            _progress = value < 0 ? 0 : (value > 1 ? 1 : value);
            Invalidate();
        }
    }

    public string ClockText
    {
        get { return _text; }
        set { _text = value; Invalidate(); }
    }

    public string Caption
    {
        get { return _caption; }
        set { _caption = value; Invalidate(); }
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        Graphics g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

        int size = Math.Min(Width, Height);
        int margin = 10;
        int thickness = 9;
        var box = new Rectangle(margin, margin, size - margin * 2, size - margin * 2);

        // 轨道
        using (var pen = new Pen(Color.FromArgb(38, 44, 58), thickness))
        {
            pen.StartCap = LineCap.Round;
            pen.EndCap = LineCap.Round;
            g.DrawArc(pen, box, -90, 360);
        }

        // 进度弧：从 12 点顺时针
        if (_progress > 0.001)
        {
            using (var br = new LinearGradientBrush(
                new Rectangle(0, 0, Width + 1, Height + 1),
                Theme.AccentLight, Theme.Accent, LinearGradientMode.ForwardDiagonal))
            using (var pen = new Pen(br, thickness))
            {
                pen.StartCap = LineCap.Round;
                pen.EndCap = LineCap.Round;
                g.DrawArc(pen, box, -90, (float)(360.0 * _progress));
            }
        }

        // 时钟数字（等宽字体，避免跳字）
        Rectangle inner = new Rectangle(0, 0, Width, Height);
        using (Font f = Theme.Mono(Math.Max(18f, size * 0.215f), FontStyle.Bold))
        {
            var r = inner;
            if (!string.IsNullOrEmpty(_caption)) r.Offset(0, -14);
            TextRenderer.DrawText(g, _text, f, r, Theme.Text,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        }

        // 说明文字放在数字下方。注意别在数字本身里写"秒"——
        // 显示的是 1:58 这种分:秒格式，配"秒后执行"会读不通。
        if (!string.IsNullOrEmpty(_caption))
        {
            var cr = new Rectangle(0, Height / 2 + (int)(size * 0.09), Width, 20);
            using (Font f = Theme.F(8.5f))
                TextRenderer.DrawText(g, _caption, f, cr, Theme.TextFaint,
                    TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        }
    }
}

// ---------------------------------------------------------------- 无边框窗体基类
// 去掉系统标题栏，自己做圆角和阴影，这样才配得上自绘内容
internal class BorderlessForm : Form
{
    private const int WM_NCHITTEST = 0x0084;
    private const int HTCAPTION = 2;
    private const int HTCLIENT = 1;

    public BorderlessForm()
    {
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.CenterScreen;
        BackColor = Theme.Bg;
        ForeColor = Theme.Text;
        Font = Theme.F(9.5f);
        DoubleBuffered = true;
        ShowInTaskbar = true;
        Padding = new Padding(1);
    }

    // 圆角窗体需要设置 Region，否则四角还是方块
    protected void ApplyRoundedRegion(int radius)
    {
        using (GraphicsPath path = RoundButton.Rounded(
            new Rectangle(0, 0, Width, Height), radius))
        {
            Region = new Region(path);
        }
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        ApplyRoundedRegion(14);
    }

    // 允许拖动窗体空白处移动窗口（无标题栏时的必需）
    protected override void WndProc(ref Message m)
    {
        if (m.Msg == WM_NCHITTEST)
        {
            base.WndProc(ref m);
            if ((int)m.Result == HTCLIENT)
            {
                // 只有顶部一段空白区作为拖动条，避免挡住按钮点击
                Point p = PointToClient(new Point(
                    (short)(m.LParam.ToInt64() & 0xFFFF),
                    (short)((m.LParam.ToInt64() >> 16) & 0xFFFF)));
                if (p.Y < 6) { m.Result = (IntPtr)HTCAPTION; return; }
            }
            return;
        }
        base.WndProc(ref m);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        // 1px 描边，让窗体边界清楚（无边框时容易被背景吞掉）
        using (var pen = new Pen(Theme.Line))
        {
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using (GraphicsPath path = RoundButton.Rounded(
                new Rectangle(0, 0, Width - 1, Height - 1), 14))
            {
                e.Graphics.DrawPath(pen, path);
            }
        }
    }
}
