import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:flutter_svg/flutter_svg.dart';
import 'package:go_router/go_router.dart';
import 'package:package_info_plus/package_info_plus.dart';
import 'package:telemetry_mobile/core/constants/app_strings.dart';
import 'package:telemetry_mobile/features/counting/screens/counting_screen.dart';
import 'package:telemetry_mobile/features/dashboard/screens/dashboard_screen.dart';
import 'package:telemetry_mobile/features/drm/screens/drm_screen.dart';
import 'package:telemetry_mobile/features/export/screens/export_list_screen.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:telemetry_mobile/features/map/screens/map_screen.dart';
import 'package:telemetry_mobile/features/about/screens/about_screen.dart';
import 'package:telemetry_mobile/features/drm/providers/drm_provider.dart';
import 'package:telemetry_mobile/features/settings/screens/settings_screen.dart';
import 'package:telemetry_mobile/core/providers/fleet_selection_provider.dart';
import 'package:telemetry_mobile/features/dashboard/providers/system_control_provider.dart';

final _rootNavigatorKey = GlobalKey<NavigatorState>();
final _shellNavigatorKey = GlobalKey<NavigatorState>();

final routerProvider = Provider<GoRouter>((ref) {
  // Trigger MQTT auto-connect (listen, not watch — avoid GoRouter rebuild)
  ref.listen(serverConfigProvider, (_, __) {});

  return GoRouter(
    navigatorKey: _rootNavigatorKey,
    initialLocation: '/dashboard',
    routes: [
      ShellRoute(
        navigatorKey: _shellNavigatorKey,
        builder: (context, state, child) => ScaffoldWithNav(child: child),
        routes: [
          GoRoute(
            path: '/dashboard',
            builder: (context, state) => const DashboardScreen(),
          ),
          GoRoute(
            path: '/map',
            builder: (context, state) => const MapScreen(),
          ),
          GoRoute(
            path: '/counting',
            builder: (context, state) => const CountingScreen(),
          ),
          GoRoute(
            path: '/drm',
            builder: (context, state) => const DrmScreen(),
          ),
          GoRoute(
            path: '/export',
            builder: (context, state) => const ExportListScreen(),
          ),
        ],
      ),
      GoRoute(
        path: '/settings',
        builder: (context, state) => const SettingsScreen(),
      ),
      GoRoute(
        path: '/about',
        builder: (context, state) => const AboutScreen(),
      ),
    ],
  );
});

class ScaffoldWithNav extends ConsumerStatefulWidget {
  const ScaffoldWithNav({required this.child, super.key});

  final Widget child;

  @override
  ConsumerState<ScaffoldWithNav> createState() => _ScaffoldWithNavState();
}

class _ScaffoldWithNavState extends ConsumerState<ScaffoldWithNav>
    with SingleTickerProviderStateMixin {
  late final AnimationController _spinCtrl;

  static const _destinations = [
    NavigationDestination(icon: Icon(Icons.dashboard), label: 'Dashboard'),
    NavigationDestination(icon: Icon(Icons.map), label: 'Map'),
    NavigationDestination(icon: Icon(Icons.people), label: 'Counting'),
    NavigationDestination(icon: Icon(Icons.memory), label: 'DRM'),
    NavigationDestination(icon: Icon(Icons.video_library), label: 'Export'),
  ];

  static const _paths = [
    '/dashboard',
    '/map',
    '/counting',
    '/drm',
    '/export',
  ];

  @override
  void initState() {
    super.initState();
    _spinCtrl = AnimationController(
      vsync: this,
      duration: const Duration(seconds: 20),
    )..repeat();
    // Auto-check system status on app start
    Future.microtask(
      () => ref.read(systemStatusProvider.notifier).checkStatus(),
    );
  }

  @override
  void dispose() {
    _spinCtrl.dispose();
    super.dispose();
  }

  int _currentIndex(BuildContext context) {
    final location = GoRouterState.of(context).matchedLocation;
    final idx = _paths.indexOf(location);
    return idx >= 0 ? idx : 0;
  }

  @override
  Widget build(BuildContext context) {
    final mqtt = ref.watch(mqttServiceProvider);
    final deviceId = mqtt.deviceId;

    return Scaffold(
      appBar: AppBar(
        toolbarHeight: 140,
        titleSpacing: 10,
        title: Row(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Padding(
              padding: const EdgeInsets.only(top: 22),
              child: RotationTransition(
                turns: _spinCtrl,
                child: SvgPicture.asset(
                  'assets/logo.svg',
                  width: 72,
                  height: 72,
                ),
              ),
            ),
            const SizedBox(width: 8),
            Expanded(
              child: FutureBuilder<PackageInfo>(
                future: PackageInfo.fromPlatform(),
                builder: (context, snap) {
                  final v = snap.data?.version ?? '...';
                  return Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      // Row 1: title + i button
                      Row(
                        children: [
                          Text(
                            '${AppStrings.appName} v$v',
                            style: const TextStyle(fontSize: 14),
                          ),
                          const Spacer(),
                          SizedBox(
                            width: 36,
                            height: 36,
                            child: IconButton(
                              padding: EdgeInsets.zero,
                              icon: const Icon(Icons.info_outline, size: 26),
                              onPressed: () => context.push('/about'),
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 6),
                      // Row 2: dropdowns + settings
                      Row(
                        children: [
                          Expanded(child: _OperatorDropdown(ref: ref)),
                          const SizedBox(width: 6),
                          Expanded(child: _BusIdDropdown(ref: ref)),
                          const SizedBox(width: 8),
                          SizedBox(
                            width: 36,
                            height: 36,
                            child: IconButton(
                              padding: EdgeInsets.zero,
                              icon: const Icon(Icons.settings, size: 26),
                              onPressed: () => context.push('/settings'),
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 6),
                      // Row 3: Start | Stop | Alarm + exit
                      Row(
                        children: [
                          const Expanded(child: _SystemControlButtons()),
                          const SizedBox(width: 6),
                          const _AlarmIndicator(),
                          const SizedBox(width: 6),
                          SizedBox(
                            width: 36,
                            height: 32,
                            child: IconButton(
                              padding: EdgeInsets.zero,
                              icon: const Icon(Icons.exit_to_app, size: 26),
                              tooltip: 'Exit',
                              onPressed: SystemNavigator.pop,
                            ),
                          ),
                        ],
                      ),
                    ],
                  );
                },
              ),
            ),
          ],
        ),
        actions: const [],
      ),
      body: widget.child,
      bottomNavigationBar: NavigationBar(
        selectedIndex: _currentIndex(context),
        onDestinationSelected: (i) => context.go(_paths[i]),
        destinations: _destinations,
      ),
    );
  }
}

class _OperatorDropdown extends StatelessWidget {
  const _OperatorDropdown({required this.ref});
  final WidgetRef ref;

  @override
  Widget build(BuildContext context) {
    final selection = ref.watch(fleetSelectionProvider);
    final label = selection.operator_ ?? 'choose';
    final dimColor = Theme.of(context)
        .colorScheme
        .onSurface
        .withValues(alpha: 0.7);

    return PopupMenuButton<String>(
      padding: EdgeInsets.zero,
      constraints: const BoxConstraints(),
      position: PopupMenuPosition.under,
      onSelected: (name) {
        final op = FleetSelectionNotifier.operators
            .firstWhere((o) => o.name == name, orElse: () => (name: '', active: false));
        if (op.active) {
          ref.read(fleetSelectionProvider.notifier).selectOperator(name);
        }
      },
      itemBuilder: (_) => FleetSelectionNotifier.operators.map((o) {
        return PopupMenuItem<String>(
          value: o.name,
          enabled: o.active,
          height: 40,
          child: Text(
            o.name,
            style: TextStyle(
              fontSize: 14,
              color: o.active ? null : Colors.grey,
              fontWeight: o.active ? FontWeight.w600 : FontWeight.normal,
            ),
          ),
        );
      }).toList(),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 5),
        decoration: BoxDecoration(
          border: Border.all(color: Colors.white.withValues(alpha: 0.7)),
          borderRadius: BorderRadius.circular(4),
        ),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Flexible(
              child: Text.rich(
                TextSpan(children: [
                  const TextSpan(
                    text: 'Operator: ',
                    style: TextStyle(fontSize: 11, color: Colors.white),
                  ),
                  TextSpan(
                    text: label,
                    style: TextStyle(fontSize: 11, color: dimColor),
                  ),
                ]),
                overflow: TextOverflow.ellipsis,
              ),
            ),
            Icon(Icons.arrow_drop_down, size: 16, color: dimColor),
          ],
        ),
      ),
    );
  }
}

class _BusIdDropdown extends StatelessWidget {
  const _BusIdDropdown({required this.ref});
  final WidgetRef ref;

  @override
  Widget build(BuildContext context) {
    final selection = ref.watch(fleetSelectionProvider);
    final label = selection.busId ?? 'find';
    final dimColor = Theme.of(context)
        .colorScheme
        .onSurface
        .withValues(alpha: 0.7);

    return PopupMenuButton<String>(
      padding: EdgeInsets.zero,
      constraints: const BoxConstraints(),
      position: PopupMenuPosition.under,
      onSelected: (id) {
        final bus = FleetSelectionNotifier.busIds
            .firstWhere((b) => b.id == id, orElse: () => (id: '', active: false));
        if (bus.active) {
          ref.read(fleetSelectionProvider.notifier).selectBusId(id);
        }
      },
      itemBuilder: (_) => FleetSelectionNotifier.busIds.map((b) {
        return PopupMenuItem<String>(
          value: b.id,
          enabled: b.active,
          height: 40,
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(
                Icons.check,
                size: 16,
                color: b.active
                    ? const Color(0xFF4CAF50)
                    : const Color(0xFF9E9E9E),
              ),
              const SizedBox(width: 6),
              Text(
                b.id,
                style: TextStyle(
                  fontSize: 14,
                  color: b.active ? null : Colors.grey,
                  fontWeight: b.active ? FontWeight.w600 : FontWeight.normal,
                ),
              ),
            ],
          ),
        );
      }).toList(),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 5),
        decoration: BoxDecoration(
          border: Border.all(color: Colors.white.withValues(alpha: 0.7)),
          borderRadius: BorderRadius.circular(4),
        ),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Flexible(
              child: Text.rich(
                TextSpan(children: [
                  const TextSpan(
                    text: 'Bus: ',
                    style: TextStyle(fontSize: 11, color: Colors.white),
                  ),
                  TextSpan(
                    text: label,
                    style: TextStyle(fontSize: 11, color: dimColor),
                  ),
                ]),
                overflow: TextOverflow.ellipsis,
              ),
            ),
            Icon(Icons.arrow_drop_down, size: 16, color: dimColor),
          ],
        ),
      ),
    );
  }
}

class _SystemControlButtons extends ConsumerWidget {
  const _SystemControlButtons();

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final status = ref.watch(systemStatusProvider);
    final busy = status.isBusy;

    // Use DRM MQTT data for accurate process count (same as settings page)
    const realNames = {'daemon', 'export', 'emitter', 'test_client', 'drm', 'mqtt', 'counting', 'video_emu', 'depth_emu', 'system'};
    final drmAsync = ref.watch(drmProcessesProvider);
    final drmRunning = drmAsync.whenOrNull(
      data: (drm) => drm.processes.where((p) => realNames.contains(p.name) && p.pid > 0).length,
    );
    final drmTotal = drmAsync.whenOrNull(
      data: (drm) => drm.processes.where((p) => realNames.contains(p.name)).length,
    );

    final running = drmRunning ?? status.runningCount;
    final total = drmTotal ?? status.processes.length;
    final label = switch (status.state) {
      SystemState.starting => 'Starting',
      SystemState.stopping => 'Stopping',
      SystemState.checking => 'Checking',
      SystemState.error => 'Error',
      _ => total > 0 ? '$running/$total running' : 'Stopped',
    };
    final isActuallyRunning = running > 0;
    final badgeColor = switch (status.state) {
      SystemState.error => const Color(0xFFDC3545),
      SystemState.starting || SystemState.stopping || SystemState.checking =>
        const Color(0xFFFFC107),
      _ => isActuallyRunning ? const Color(0xFF198754) : const Color(0xFF6C757D),
    };

    return Row(
      children: [
        Expanded(
          child: SizedBox(
            height: 32,
            child: ElevatedButton(
              onPressed: busy
                  ? null
                  : () => ref.read(systemStatusProvider.notifier).startSystem(),
              style: ElevatedButton.styleFrom(
                backgroundColor: const Color(0xFF198754),
                foregroundColor: Colors.white,
                padding: const EdgeInsets.symmetric(horizontal: 8),
                textStyle: const TextStyle(fontSize: 13),
                minimumSize: Size.zero,
                tapTargetSize: MaterialTapTargetSize.shrinkWrap,
              ),
              child: const Text('Start'),
            ),
          ),
        ),
        const SizedBox(width: 6),
        Expanded(
          child: SizedBox(
            height: 32,
            child: ElevatedButton(
              onPressed: busy
                  ? null
                  : () => ref.read(systemStatusProvider.notifier).stopSystem(),
              style: ElevatedButton.styleFrom(
                backgroundColor: const Color(0xFFDC3545),
                foregroundColor: Colors.white,
                padding: const EdgeInsets.symmetric(horizontal: 8),
                textStyle: const TextStyle(fontSize: 13),
                minimumSize: Size.zero,
                tapTargetSize: MaterialTapTargetSize.shrinkWrap,
              ),
              child: const Text('Stop'),
            ),
          ),
        ),
        const SizedBox(width: 6),
        Expanded(
          child: SizedBox(
            height: 32,
            child: Center(
              child: Text(
                label,
                style: const TextStyle(
                  color: Colors.white,
                  fontSize: 12,
                  fontWeight: FontWeight.w600,
                ),
              ),
            ),
          ),
        ),
      ],
    );
  }
}

class _AlarmIndicator extends ConsumerStatefulWidget {
  const _AlarmIndicator();

  @override
  ConsumerState<_AlarmIndicator> createState() => _AlarmIndicatorState();
}

class _AlarmIndicatorState extends ConsumerState<_AlarmIndicator>
    with SingleTickerProviderStateMixin {
  late final AnimationController _blinkCtrl;

  @override
  void initState() {
    super.initState();
    _blinkCtrl = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 600),
    );
  }

  @override
  void dispose() {
    _blinkCtrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final scenario = ref.watch(drmScenarioProvider).valueOrNull;
    final isAlarm = scenario != null &&
        scenario.active &&
        scenario.accidentTriggered;

    if (isAlarm && !_blinkCtrl.isAnimating) {
      _blinkCtrl.repeat(reverse: true);
    } else if (!isAlarm && _blinkCtrl.isAnimating) {
      _blinkCtrl.stop();
      _blinkCtrl.value = 1.0;
    }

    final content = Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Container(
          width: 12,
          height: 12,
          decoration: BoxDecoration(
            color: isAlarm ? Colors.red : const Color(0xFF4A90D9),
            shape: BoxShape.circle,
          ),
        ),
        const SizedBox(width: 4),
        Text(
          'Alarm',
          style: TextStyle(
            fontSize: 12,
            color: isAlarm ? Colors.red : const Color(0xFF4A90D9),
            fontWeight: FontWeight.w600,
          ),
        ),
      ],
    );

    return FadeTransition(
      opacity: isAlarm
          ? _blinkCtrl
          : const AlwaysStoppedAnimation(1.0),
      child: content,
    );
  }
}
