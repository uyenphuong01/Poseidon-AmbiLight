import 'dart:async';
import 'package:flutter/material.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';

const _base = '12345678-1234-5678-1234-56789abc';
final Guid kServiceUuid = Guid('${_base}0000');
final Guid kCfgUuid = Guid('${_base}0001');
final Guid kSpecUuid = Guid('${_base}0002');

enum LedMode { music, rainbow, solid }

class LedController extends ChangeNotifier {
  BluetoothDevice? _device;
  BluetoothCharacteristic? _cfg, _spec;
  final List<StreamSubscription> _subs = [];
  Timer? _throttle;

  bool connected = false;
  bool power = true;
  LedMode mode = LedMode.music;
  int hue = 160, sat = 255, brightness = 160, sensitivity = 128;

  List<int> bands = List.filled(16, 0);
  int bass = 0, mid = 0, treble = 0;
  bool beat = false;

  String get name => _device?.platformName ?? 'AmbiLED';
  Color get color =>
      HSVColor.fromAHSV(1, hue * 360 / 255, sat / 255, 1).toColor();

  Future<void> connect(BluetoothDevice d) async {
    await d.connect(timeout: const Duration(seconds: 10));
    _device = d;
    final services = await d.discoverServices();
    final svc = services.firstWhere((s) => s.uuid == kServiceUuid);
    _cfg = svc.characteristics.firstWhere((c) => c.uuid == kCfgUuid);
    _spec = svc.characteristics.firstWhere((c) => c.uuid == kSpecUuid);

    _subs.add(d.connectionState.listen((s) {
      if (s == BluetoothConnectionState.disconnected) {
        connected = false;
        notifyListeners();
      }
    }));
    _subs.add(_spec!.onValueReceived.listen(_onSpec));
    _subs.add(_cfg!.onValueReceived.listen(_onCfg));
    await _spec!.setNotifyValue(true);
    await _cfg!.setNotifyValue(true);
    _onCfg(await _cfg!.read());
    connected = true;
    notifyListeners();
  }

  Future<void> disconnect() async {
    for (final s in _subs) {
      await s.cancel();
    }
    _subs.clear();
    await _device?.disconnect();
    connected = false;
    notifyListeners();
  }

  void _onSpec(List<int> v) {
    if (v.length < 20) return;
    bands = v.sublist(0, 16);
    bass = v[16];
    mid = v[17];
    treble = v[18];
    beat = v[19] != 0;
    notifyListeners();
  }

  void _onCfg(List<int> v) {
    if (v.length < 6) return;
    power = v[0] != 0;
    mode = LedMode.values[v[1].clamp(0, LedMode.values.length - 1)];
    hue = v[2];
    sat = v[3];
    brightness = v[4];
    sensitivity = v[5];
    notifyListeners();
  }

  // Throttle: gửi tối đa ~25 gói/s, luôn là giá trị mới nhất.
  void _push() {
    notifyListeners();
    if (_throttle?.isActive ?? false) return;
    _throttle = Timer(const Duration(milliseconds: 40), _send);
  }

  Future<void> _send() async {
    final c = _cfg;
    if (c == null || !connected) return;
    await c.write(
      [power ? 1 : 0, mode.index, hue, sat, brightness, sensitivity],
      withoutResponse: true,
    );
  }

  void setPower(bool v) { power = v; _push(); }
  void setMode(LedMode v) { mode = v; _push(); }
  void setHue(int v) { hue = v; _push(); }
  void setSat(int v) { sat = v; _push(); }
  void setBrightness(int v) { brightness = v; _push(); }
  void setSensitivity(int v) { sensitivity = v; _push(); }

  @override
  void dispose() {
    for (final s in _subs) {
      s.cancel();
    }
    _throttle?.cancel();
    super.dispose();
  }
}