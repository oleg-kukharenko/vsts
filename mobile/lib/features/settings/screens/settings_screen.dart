import 'package:telemetry_mobile/core/constants/server_defaults.dart';
import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:flutter_svg/flutter_svg.dart';
import 'package:package_info_plus/package_info_plus.dart';
import 'package:telemetry_mobile/core/constants/app_colors.dart';
import 'package:telemetry_mobile/core/constants/app_strings.dart';
import 'package:telemetry_mobile/data/services/update_service.dart';
import 'package:telemetry_mobile/features/dashboard/providers/system_control_provider.dart';
import 'package:telemetry_mobile/features/drm/providers/drm_provider.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:telemetry_mobile/features/settings/providers/settings_provider.dart';

class SettingsScreen extends ConsumerStatefulWidget {
  const SettingsScreen({super.key});

  @override
  ConsumerState<SettingsScreen> createState() => _SettingsScreenState();
}

class _SettingsScreenState extends ConsumerState<SettingsScreen> {
  bool _checking = false;
  bool _downloading = false;
  bool _downloaded = false;
  double _progress = 0;
  String? _updateMessage;

  Future<void> _onUpdateTap() async {
    // If APK was already downloaded, just re-open the installer
    if (_downloaded) {
      final ok = await UpdateService.openInstaller();
      if (!ok && mounted) {
        setState(() {
          _updateMessage = 'Could not open installer. Check app permissions.';
        });
      }
      return;
    }

    setState(() {
      _checking = true;
      _updateMessage = null;
    });

    final apiService = ref.read(apiServiceProvider);
    final updateService = UpdateService(apiService: apiService);

    final update = await updateService.checkForUpdate();

    if (update == null) {
      if (mounted) {
        setState(() {
          _checking = false;
          _updateMessage = 'You have the latest version';
        });
      }
      return;
    }

    if (mounted) {
      setState(() {
        _checking = false;
        _downloading = true;
        _progress = 0;
        _updateMessage = 'Downloading v${update.version}...';
      });
    }

    try {
      await updateService.download(
        onProgress: (p) {
          if (mounted) setState(() => _progress = p);
        },
      );

      if (mounted) {
        setState(() {
          _downloading = false;
          _downloaded = true;
          _updateMessage = 'Opening installer...';
        });
      }

      // Open the installer right after download
      final ok = await UpdateService.openInstaller();
      if (mounted) {
        setState(() {
          _updateMessage = ok
              ? 'Tap again if installer was dismissed'
              : 'Could not open installer. Check app permissions.';
        });
      }
    } on Exception catch (e) {
      if (mounted) {
        setState(() {
          _downloading = false;
          _updateMessage = 'Download failed: $e';
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final themeMode = ref.watch(themeModeProvider);

    return Scaffold(
      appBar: AppBar(title: const Text(AppStrings.settings)),
      body: ListView(
        children: [
          // System Control
          const _SectionHeader('System Control'),
          const _SystemControlSection(),
          const Divider(),

          // Server info
          const _SectionHeader(AppStrings.serverHost),
          const ListTile(
            leading: Icon(Icons.dns),
            title: Text(ServerDefaults.host),
            subtitle: Text('MQTT via WS, API via HTTPS'),
          ),
          const Divider(),

          // Update
          const _SectionHeader('Update'),
          ListTile(
            leading: _downloading
                ? SizedBox(
                    width: 24,
                    height: 24,
                    child: CircularProgressIndicator(
                      value: _progress > 0 ? _progress : null,
                      strokeWidth: 2.5,
                    ),
                  )
                : _checking
                    ? const SizedBox(
                        width: 24,
                        height: 24,
                        child: CircularProgressIndicator(strokeWidth: 2.5),
                      )
                    : Icon(
                        _downloaded
                            ? Icons.install_mobile
                            : Icons.system_update,
                      ),
            title: Text(
              _downloading
                  ? 'Downloading... ${(_progress * 100).toInt()}%'
                  : _downloaded
                      ? 'Install update'
                      : AppStrings.checkUpdates,
            ),
            subtitle: _updateMessage != null ? Text(_updateMessage!) : null,
            onTap: (_checking || _downloading) ? null : _onUpdateTap,
          ),
          const Divider(),

          // Theme
          const _SectionHeader(AppStrings.theme),
          ...ThemeMode.values.map(
            (mode) => RadioListTile<ThemeMode>(
              title: Text(_themeName(mode)),
              value: mode,
              groupValue: themeMode,
              onChanged: (v) {
                if (v != null) {
                  ref.read(themeModeProvider.notifier).setThemeMode(v);
                }
              },
            ),
          ),
          const Divider(),

          // About
          const _SectionHeader(AppStrings.about),
          FutureBuilder<PackageInfo>(
            future: PackageInfo.fromPlatform(),
            builder: (context, snap) {
              final info = snap.data;
              final version = info?.version ?? '...';
              return ListTile(
                leading: const Icon(Icons.info_outline),
                title: Text('v$version'),
                onTap: () => showAboutDialog(
                  context: context,
                  applicationName: AppStrings.appName,
                  applicationVersion: version,
                  applicationIcon: SvgPicture.asset('assets/logo.svg', width: 48, height: 48),
                  children: [
                    const Text(
                      'VSTS Mobile is a real-time vehicle telemetry monitoring '
                      'application. It provides a live dashboard with camera feeds, '
                      'GPS tracking, sensor data, CAN bus telemetry, DRM process '
                      'management, and on-demand video export with playback and sharing.',
                    ),
                  ],
                ),
              );
            },
          ),

        ],
      ),
    );
  }


  String _themeName(ThemeMode mode) => switch (mode) {
        ThemeMode.light => AppStrings.lightTheme,
        ThemeMode.dark => AppStrings.darkTheme,
        ThemeMode.system => AppStrings.systemTheme,
      };
}

class _SystemControlSection extends ConsumerStatefulWidget {
  const _SystemControlSection();

  @override
  ConsumerState<_SystemControlSection> createState() =>
      _SystemControlSectionState();
}

class _SystemControlSectionState
    extends ConsumerState<_SystemControlSection> {
  bool _expanded = false;

  static const _processLabels = {
    'emitter_video_gui': 'Video Emitter',
    'emitter_telemetry': 'Telemetry Emitter',
    'emitter_depth': 'Depth Emitter',
    'telemetry_poc': 'Daemon',
    'drm_manager': 'DRM Manager',
    'mqtt_export_service': 'MQTT Export',
    'passenger_counter': 'Passenger Counter',
  };

  @override
  void initState() {
    super.initState();
    Future.microtask(
      () => ref.read(systemStatusProvider.notifier).checkStatus(),
    );
  }

  @override
  Widget build(BuildContext context) {
    final status = ref.watch(systemStatusProvider);
    final theme = Theme.of(context);

    // Show action log overlay when actions arrive
    ref.listen<SystemStatus>(systemStatusProvider, (prev, next) {
      if (next.actions.isNotEmpty && !next.isBusy) {
        _showActionLog(context, next.actions);
      }
    });

    // Override status with DRM MQTT data when available
    final drmAsync = ref.watch(drmProcessesProvider);
    final drmRunning = drmAsync.whenOrNull(data: (drm) {
      const realNames = {'daemon', 'export', 'emitter', 'test_client', 'drm', 'mqtt', 'counting'};
      return drm.processes.where((p) => realNames.contains(p.name) && p.pid > 0).isNotEmpty;
    });

    final effectiveState = drmRunning == true
        ? SystemState.running
        : status.isBusy ? status.state : status.state;

    final (icon, color, label) = switch (effectiveState) {
      SystemState.running => (Icons.power, AppColors.success, 'Running'),
      SystemState.stopped => (Icons.power_off, Colors.red, 'Stopped'),
      SystemState.checking => (Icons.sync, Colors.orange, 'Checking...'),
      SystemState.starting => (
          Icons.rocket_launch,
          Colors.orange,
          'Starting...'
        ),
      SystemState.stopping => (
          Icons.stop_circle,
          Colors.orange,
          'Stopping...'
        ),
      SystemState.error => (Icons.error, Colors.red, 'Error'),
      SystemState.unknown => (Icons.help_outline, Colors.grey, 'Unknown'),
    };

    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 16),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          const SizedBox(height: 4),
          // Status row
          Row(
            children: [
              Icon(icon, color: color, size: 20),
              const SizedBox(width: 8),
              Text(label, style: theme.textTheme.bodyMedium?.copyWith(
                color: color,
                fontWeight: FontWeight.bold,
              )),
              ref.watch(drmProcessesProvider).whenOrNull(
                data: (drm) {
                  const realNames = {'daemon', 'export', 'emitter', 'test_client', 'drm', 'mqtt', 'counting'};
                  final real = drm.processes.where((p) => realNames.contains(p.name));
                  final running = real.where((p) => p.pid > 0).length;
                  final total = real.length;
                  return Row(children: [
                    const SizedBox(width: 6),
                    Text('($running/$total)', style: theme.textTheme.bodySmall),
                  ]);
                },
              ) ?? const SizedBox.shrink(),
              const Spacer(),
              if (!status.isBusy)
                IconButton(
                  icon: const Icon(Icons.refresh, size: 20),
                  onPressed: () =>
                      ref.read(systemStatusProvider.notifier).checkStatus(),
                  padding: EdgeInsets.zero,
                  constraints: const BoxConstraints(),
                ),
            ],
          ),
          if (status.errorMessage != null)
            Padding(
              padding: const EdgeInsets.only(top: 4),
              child: Text(
                status.errorMessage!,
                style: theme.textTheme.bodySmall?.copyWith(color: Colors.red),
                maxLines: 2,
                overflow: TextOverflow.ellipsis,
              ),
            ),
          const SizedBox(height: 8),
          // Buttons
          Row(
            children: [
              Expanded(
                child: FilledButton.icon(
                  onPressed: status.isBusy
                      ? null
                      : () => ref
                          .read(systemStatusProvider.notifier)
                          .startSystem(),
                  icon: status.state == SystemState.starting
                      ? const SizedBox(
                          width: 16,
                          height: 16,
                          child: CircularProgressIndicator(strokeWidth: 2),
                        )
                      : const Icon(Icons.play_arrow, size: 18),
                  label: const Text('Start'),
                ),
              ),
              const SizedBox(width: 8),
              Expanded(
                child: FilledButton.icon(
                  onPressed: status.isBusy
                      ? null
                      : () => _confirmStop(context),
                  style: FilledButton.styleFrom(
                    backgroundColor: Colors.red.shade700,
                  ),
                  icon: status.state == SystemState.stopping
                      ? const SizedBox(
                          width: 16,
                          height: 16,
                          child: CircularProgressIndicator(strokeWidth: 2),
                        )
                      : const Icon(Icons.stop, size: 18),
                  label: const Text('Stop'),
                ),
              ),
            ],
          ),
          // Process list (expandable)
          if (status.processes.isNotEmpty) ...[
            const SizedBox(height: 8),
            GestureDetector(
              onTap: () => setState(() => _expanded = !_expanded),
              child: Row(
                children: [
                  Icon(
                    _expanded ? Icons.expand_less : Icons.expand_more,
                    size: 18,
                    color: Colors.grey,
                  ),
                  Text(
                    'Processes',
                    style:
                        theme.textTheme.bodySmall?.copyWith(color: Colors.grey),
                  ),
                ],
              ),
            ),
            if (_expanded)
              Padding(
                padding: const EdgeInsets.only(top: 4),
                child: Wrap(
                  spacing: 12,
                  runSpacing: 4,
                  children: status.processes.map((p) {
                    return Row(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        Container(
                          width: 8,
                          height: 8,
                          decoration: BoxDecoration(
                            color: p.running
                                ? AppColors.success
                                : Colors.grey.shade400,
                            shape: BoxShape.circle,
                          ),
                        ),
                        const SizedBox(width: 4),
                        Text(p.name, style: theme.textTheme.bodySmall),
                      ],
                    );
                  }).toList(),
                ),
              ),
          ],
          const SizedBox(height: 8),
        ],
      ),
    );
  }

  void _confirmStop(BuildContext context) {
    showDialog<void>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Stop System?'),
        content: const Text('All processes will be terminated.'),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(ctx),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () {
              Navigator.pop(ctx);
              ref.read(systemStatusProvider.notifier).stopSystem();
            },
            style: FilledButton.styleFrom(
              backgroundColor: Colors.red.shade700,
            ),
            child: const Text('Stop'),
          ),
        ],
      ),
    );
  }

  void _showActionLog(BuildContext context, List<ActionInfo> actions) {
    final overlay = OverlayEntry(
      builder: (ctx) => _ActionLogOverlay(actions: actions),
    );
    Overlay.of(context).insert(overlay);
    // Auto-dismiss after actions animation + 2 seconds
    final displayTime = actions.length * 120 + 2000;
    Future.delayed(Duration(milliseconds: displayTime), () {
      overlay.remove();
    });
  }
}

class _ActionLogOverlay extends StatefulWidget {
  const _ActionLogOverlay({required this.actions});

  final List<ActionInfo> actions;

  @override
  State<_ActionLogOverlay> createState() => _ActionLogOverlayState();
}

class _ActionLogOverlayState extends State<_ActionLogOverlay>
    with SingleTickerProviderStateMixin {
  late final AnimationController _fadeCtrl;
  final List<int> _visibleIndices = [];

  static const _labels = {
    'emitter_video_gui': 'Video Emitter',
    'emitter_telemetry': 'Telemetry Emitter',
    'emitter_depth': 'Depth Emitter',
    'telemetry_poc': 'Daemon',
    'drm_manager': 'DRM Manager',
    'mqtt_export_service': 'MQTT Export',
    'passenger_counter': 'Passenger Counter',
  };

  @override
  void initState() {
    super.initState();
    _fadeCtrl = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 300),
    )..forward();
    _revealActions();
  }

  Future<void> _revealActions() async {
    for (var i = 0; i < widget.actions.length; i++) {
      await Future.delayed(const Duration(milliseconds: 120));
      if (mounted) {
        setState(() => _visibleIndices.add(i));
      }
    }
    // Start fade out after 2 seconds
    await Future.delayed(const Duration(seconds: 2));
    if (mounted) _fadeCtrl.reverse();
  }

  @override
  void dispose() {
    _fadeCtrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return Positioned(
      bottom: 24,
      right: 16,
      child: FadeTransition(
        opacity: _fadeCtrl,
        child: Material(
          elevation: 8,
          borderRadius: BorderRadius.circular(8),
          color: const Color(0xFF1a1a2e),
          child: Padding(
            padding: const EdgeInsets.all(12),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: [
                for (var i = 0; i < widget.actions.length; i++)
                  AnimatedOpacity(
                    opacity: _visibleIndices.contains(i) ? 1.0 : 0.0,
                    duration: const Duration(milliseconds: 200),
                    child: _buildLine(widget.actions[i]),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _buildLine(ActionInfo action) {
    final label = _labels[action.name] ?? action.name;
    final (icon, color) = switch (action.action) {
      'started' => (Icons.play_arrow, Colors.green),
      'stopped' => (Icons.stop, Colors.red),
      'already_running' => (Icons.check, Colors.grey),
      _ => (Icons.remove, Colors.grey),
    };
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 1),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Icon(icon, size: 14, color: color),
          const SizedBox(width: 6),
          Text(
            label,
            style: TextStyle(color: color, fontSize: 12),
          ),
          const SizedBox(width: 6),
          Text(
            action.action.replaceAll('_', ' '),
            style: const TextStyle(color: Colors.grey, fontSize: 11),
          ),
        ],
      ),
    );
  }
}

class _SectionHeader extends StatelessWidget {
  const _SectionHeader(this.title);

  final String title;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 16, 16, 4),
      child: Text(
        title,
        style: Theme.of(context).textTheme.titleSmall?.copyWith(
              color: Theme.of(context).colorScheme.primary,
            ),
      ),
    );
  }
}

