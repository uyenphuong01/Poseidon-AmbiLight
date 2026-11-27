import 'dart:async';
import 'dart:io' show Platform;
import 'package:flutter/material.dart';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import 'package:permission_handler/permission_handler.dart';
import 'led_controller.dart';
import 'control_page.dart';

void main() {
  FlutterBluePlus.setLogLevel(LogLevel.verbose, color: false);
  runApp(const AmbiApp());
}

class AmbiApp extends StatelessWidget {
  const AmbiApp({super.key});
  @override
  Widget build(BuildContext context) => MaterialApp(
        title: 'AmbiLED',
        theme: ThemeData(
            colorSchemeSeed: Colors.deepPurple, brightness: Brightness.dark),
        home: const ScanPage(),
      );
}

class ScanPage extends StatefulWidget {
  const ScanPage({super.key});
  @override
  State<ScanPage> createState() => _ScanPageState();
}

class _ScanPageState extends State<ScanPage> {
  List<ScanResult> _results = [];
  bool _scanning = false;
  BluetoothAdapterState _adapter = BluetoothAdapterState.unknown;
  final List<StreamSubscription> _subs = [];

  @override
  void initState() {
    super.initState();
    _subs.add(FlutterBluePlus.adapterState.listen((s) {
      if (!mounted) return;
      setState(() => _adapter = s);
      if (s == BluetoothAdapterState.on) _scan(); // Bluetooth bật thì tự quét
    }));
    _subs.add(FlutterBluePlus.scanResults.listen((r) {
      if (mounted) setState(() => _results = r);
    }));
    _subs.add(FlutterBluePlus.isScanning.listen((s) {
      if (mounted) setState(() => _scanning = s);
    }));
  }

  Future<bool> _ensurePermissions() async {
    if (!Platform.isAndroid) return true;
    final res = await [
      Permission.bluetoothScan,
      Permission.bluetoothConnect,
      Permission.locationWhenInUse, // chỉ cần cho Android 11 trở xuống
    ].request();

    final scan = res[Permission.bluetoothScan];
    final conn = res[Permission.bluetoothConnect];
    final ok = (scan?.isGranted ?? false) && (conn?.isGranted ?? false);
    if (!ok) {
      _toast('Cần cấp quyền "Thiết bị ở gần" cho ứng dụng');
      if ((scan?.isPermanentlyDenied ?? false) ||
          (conn?.isPermanentlyDenied ?? false)) {
        await openAppSettings(); // bị từ chối vĩnh viễn: mở thẳng trang cài đặt
      }
    }
    return ok;
  }

  Future<void> _scan() async {
    if (_scanning) return;
    if (!await _ensurePermissions()) return;
    if (Platform.isAndroid &&
        FlutterBluePlus.adapterStateNow != BluetoothAdapterState.on) {
      try {
        await FlutterBluePlus.turnOn(); // hộp thoại bật Bluetooth của hệ thống
      } catch (_) {}
    }
    try {
      await FlutterBluePlus.startScan(
        withServices: [kServiceUuid],
        timeout: const Duration(seconds: 8),
      );
    } catch (e) {
      _toast('Không quét được (BT: ${_adapter.name}): $e');
    }
  }

  Future<void> _connect(ScanResult r) async {
    await FlutterBluePlus.stopScan();
    final ctrl = LedController();
    try {
      await ctrl.connect(r.device);
      if (!mounted) return;
      await Navigator.push(context,
          MaterialPageRoute(builder: (_) => ControlPage(ctrl: ctrl)));
    } catch (e) {
      _toast('Kết nối thất bại: $e');
    }
    _scan();
  }

  void _toast(String m) {
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(m)));
  }

  @override
  void dispose() {
    for (final s in _subs) {
      s.cancel();
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Tìm đèn AmbiLED')),
      body: _results.isEmpty
          ? Center(
              child: Text(
                _scanning
                    ? 'Đang quét...'
                    : 'Không thấy đèn nào\nBluetooth: ${_adapter.name}',
                textAlign: TextAlign.center,
              ),
            )
          : ListView(
              children: [
                for (final r in _results)
                  ListTile(
                    leading: const Icon(Icons.lightbulb_outline),
                    title: Text(r.device.platformName.isEmpty
                        ? 'AmbiLED'
                        : r.device.platformName),
                    subtitle: Text(r.device.remoteId.str),
                    trailing: Text('${r.rssi} dBm'),
                    onTap: () => _connect(r),
                  ),
              ],
            ),
      floatingActionButton: FloatingActionButton.extended(
        onPressed: _scanning ? null : _scan,
        icon: const Icon(Icons.bluetooth_searching),
        label: Text(_scanning ? 'Đang quét' : 'Quét lại'),
      ),
    );
  }
}