import 'package:flutter/material.dart';
import 'led_controller.dart';

class ControlPage extends StatelessWidget {
  final LedController ctrl;
  const ControlPage({super.key, required this.ctrl});

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: ctrl,
      builder: (context, _) {
        if (!ctrl.connected) {
          WidgetsBinding.instance.addPostFrameCallback((_) {
            if (context.mounted && Navigator.canPop(context)) {
              Navigator.pop(context);
            }
          });
        }
        return Scaffold(
          appBar: AppBar(
            title: Text(ctrl.name),
            actions: [
              IconButton(
                icon: const Icon(Icons.link_off),
                tooltip: 'Ngắt kết nối',
                onPressed: () async {
                  await ctrl.disconnect();
                },
              ),
            ],
          ),
          body: ListView(
            padding: const EdgeInsets.all(16),
            children: [
              _SpectrumCard(ctrl: ctrl),
              const SizedBox(height: 8),
              SwitchListTile(
                title: const Text('Bật / tắt LED'),
                value: ctrl.power,
                onChanged: ctrl.setPower,
              ),
              const SizedBox(height: 8),
              SegmentedButton<LedMode>(
                segments: const [
                  ButtonSegment(
                      value: LedMode.music,
                      icon: Icon(Icons.graphic_eq),
                      label: Text('Nhạc')),
                  ButtonSegment(
                      value: LedMode.rainbow,
                      icon: Icon(Icons.gradient),
                      label: Text('Cầu vồng')),
                  ButtonSegment(
                      value: LedMode.solid,
                      icon: Icon(Icons.circle),
                      label: Text('Một màu')),
                ],
                selected: {ctrl.mode},
                onSelectionChanged: (s) => ctrl.setMode(s.first),
              ),
              const SizedBox(height: 20),
              _label('Màu sắc (hue)', ctrl.color),
              _GradientSlider(
                value: ctrl.hue.toDouble(),
                max: 255,
                colors: List.generate(
                    7,
                    (i) =>
                        HSVColor.fromAHSV(1, i * 60.0, 1, 1).toColor()),
                onChanged: (v) => ctrl.setHue(v.round()),
              ),
              _label('Độ bão hòa', null),
              _GradientSlider(
                value: ctrl.sat.toDouble(),
                max: 255,
                colors: [
                  Colors.white,
                  HSVColor.fromAHSV(1, ctrl.hue * 360 / 255, 1, 1).toColor()
                ],
                onChanged: (v) => ctrl.setSat(v.round()),
              ),
              _label('Độ sáng', null),
              Slider(
                value: ctrl.brightness.toDouble(),
                max: 255,
                onChanged: (v) => ctrl.setBrightness(v.round()),
              ),
              _label('Độ nhạy âm thanh', null),
              Slider(
                value: ctrl.sensitivity.toDouble(),
                max: 255,
                onChanged: ctrl.mode == LedMode.music
                    ? (v) => ctrl.setSensitivity(v.round())
                    : null,
              ),
            ],
          ),
        );
      },
    );
  }

  Widget _label(String t, Color? c) => Padding(
        padding: const EdgeInsets.only(top: 8),
        child: Row(children: [
          Text(t, style: const TextStyle(fontWeight: FontWeight.w600)),
          if (c != null) ...[
            const SizedBox(width: 8),
            CircleAvatar(radius: 8, backgroundColor: c),
          ],
        ]),
      );
}

class _GradientSlider extends StatelessWidget {
  final double value, max;
  final List<Color> colors;
  final ValueChanged<double> onChanged;
  const _GradientSlider(
      {required this.value,
      required this.max,
      required this.colors,
      required this.onChanged});

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      height: 36,
      child: Stack(alignment: Alignment.center, children: [
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 24),
          child: Container(
            height: 12,
            decoration: BoxDecoration(
              borderRadius: BorderRadius.circular(6),
              gradient: LinearGradient(colors: colors),
            ),
          ),
        ),
        SliderTheme(
          data: SliderTheme.of(context).copyWith(
            trackHeight: 12,
            activeTrackColor: Colors.transparent,
            inactiveTrackColor: Colors.transparent,
          ),
          child: Slider(value: value, max: max, onChanged: onChanged),
        ),
      ]),
    );
  }
}

class _SpectrumCard extends StatelessWidget {
  final LedController ctrl;
  const _SpectrumCard({required this.ctrl});

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(children: [
          SizedBox(
            height: 140,
            width: double.infinity,
            child: CustomPaint(
                painter: _SpectrumPainter(ctrl.bands, ctrl.hue, ctrl.power)),
          ),
          const SizedBox(height: 8),
          Row(
            mainAxisAlignment: MainAxisAlignment.spaceEvenly,
            children: [
              _chip('Bass', ctrl.bass),
              _chip('Mid', ctrl.mid),
              _chip('Treble', ctrl.treble),
              Icon(Icons.circle,
                  size: 16,
                  color: ctrl.beat ? Colors.amber : Colors.white24),
            ],
          ),
        ]),
      ),
    );
  }

  Widget _chip(String n, int v) => Column(children: [
        Text(n, style: const TextStyle(fontSize: 12)),
        SizedBox(
            width: 56,
            child: LinearProgressIndicator(value: v / 255, minHeight: 6)),
      ]);
}

class _SpectrumPainter extends CustomPainter {
  final List<int> bands;
  final int hue;
  final bool on;
  _SpectrumPainter(this.bands, this.hue, this.on);

  @override
  void paint(Canvas canvas, Size size) {
    final n = bands.length;
    final w = size.width / n;
    for (var i = 0; i < n; i++) {
      // cùng công thức màu với firmware: hue + i*8 (thang 0..255)
      final h = ((hue + i * 8) % 256) * 360 / 255;
      final paint = Paint()
        ..color = HSVColor.fromAHSV(on ? 1 : 0.3, h, 1, 1).toColor();
      final bh = size.height * bands[i] / 255;
      canvas.drawRRect(
        RRect.fromRectAndRadius(
          Rect.fromLTWH(i * w + 2, size.height - bh, w - 4, bh),
          const Radius.circular(3),
        ),
        paint,
      );
    }
  }

  @override
  bool shouldRepaint(_SpectrumPainter old) => true;
}