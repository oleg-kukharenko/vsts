import 'dart:math';

import 'package:flutter/material.dart';
import 'package:flutter_map/flutter_map.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:latlong2/latlong.dart';
import 'package:telemetry_mobile/core/constants/app_colors.dart';
import 'package:telemetry_mobile/core/utils/formatters.dart';
import 'package:telemetry_mobile/core/widgets/connection_banner.dart';
import 'package:telemetry_mobile/features/drm/providers/drm_provider.dart';
import 'package:telemetry_mobile/features/map/providers/map_provider.dart';

class MapScreen extends ConsumerStatefulWidget {
  const MapScreen({super.key});

  @override
  ConsumerState<MapScreen> createState() => _MapScreenState();
}

class _MapScreenState extends ConsumerState<MapScreen>
    with SingleTickerProviderStateMixin {
  final _mapController = MapController();
  late final AnimationController _blinkCtrl;
  bool _initialCentered = false;

  // Static buses scattered around the area (mustard)
  static const _staticBuses = [
    (lat: 46.0581, lon: 14.4968, id: 'DEMO-002'),
    (lat: 46.0537, lon: 14.5151, id: 'DEMO-003'),
    (lat: 46.0490, lon: 14.4905, id: 'DEMO-004'),
    (lat: 46.0446, lon: 14.5108, id: 'DEMO-005'),
    (lat: 46.0422, lon: 14.4976, id: 'DEMO-006'),
    (lat: 46.0554, lon: 14.5208, id: 'DEMO-007'),
  ];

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
    _mapController.dispose();
    super.dispose();
  }

  void _showBusInfo(BuildContext context, String operator_, String busId) {
    ScaffoldMessenger.of(context).clearSnackBars();
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text('Operator: $operator_  |  Bus ID: $busId'),
        duration: const Duration(seconds: 3),
        behavior: SnackBarBehavior.floating,
      ),
    );
  }

  /// Handle map tap: check if user tapped near any bus marker
  void _onMapTap(TapPosition tapPosition, LatLng point) {
    final camera = _mapController.camera;
    final tapPx = camera.latLngToScreenPoint(point);

    // Check static buses
    for (final b in _staticBuses) {
      final busPx = camera.latLngToScreenPoint(LatLng(b.lat, b.lon));
      final dx = tapPx.x - busPx.x;
      final dy = tapPx.y - busPx.y;
      if (sqrt(dx * dx + dy * dy) < 22) {
        _showBusInfo(context, 'Example Transit', b.id);
        return;
      }
    }

    // Check our moving bus
    final gps = ref.read(gpsProvider).valueOrNull;
    if (gps != null) {
      final busPx = camera.latLngToScreenPoint(LatLng(gps.lat, gps.lon));
      final dx = tapPx.x - busPx.x;
      final dy = tapPx.y - busPx.y;
      if (sqrt(dx * dx + dy * dy) < 24) {
        _showBusInfo(context, 'Example Transit', 'DEMO-001');
        return;
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final gpsAsync = ref.watch(gpsProvider);
    final track = ref.watch(trackHistoryProvider);
    final canAsync = ref.watch(canProvider);
    final scenario = ref.watch(drmScenarioProvider).valueOrNull;
    final isAccident = scenario != null &&
        scenario.active &&
        scenario.accidentTriggered;

    // Drive blink animation
    if (isAccident && !_blinkCtrl.isAnimating) {
      _blinkCtrl.repeat(reverse: true);
    } else if (!isAccident && _blinkCtrl.isAnimating) {
      _blinkCtrl.stop();
      _blinkCtrl.value = 1.0;
    }

    final currentPos = gpsAsync.valueOrNull;
    final center = currentPos != null
        ? LatLng(currentPos.lat, currentPos.lon)
        : const LatLng(46.0529, 14.5043); // demo route area

    // Center map once on first GPS fix
    if (!_initialCentered && currentPos != null) {
      _initialCentered = true;
      WidgetsBinding.instance.addPostFrameCallback((_) {
        _mapController.move(center, _mapController.camera.zoom);
      });
    }

    return Column(
      children: [
        const ConnectionBanner(),
        Expanded(
          child: Stack(
            children: [
              FlutterMap(
                mapController: _mapController,
                options: MapOptions(
                  initialCameraFit: CameraFit.coordinates(
                    coordinates: [
                      const LatLng(46.0504, 14.5053), // dynamic bus start
                      for (final b in _staticBuses) LatLng(b.lat, b.lon),
                    ],
                    padding: const EdgeInsets.all(40),
                  ),
                  interactionOptions: const InteractionOptions(
                    flags: InteractiveFlag.all,
                  ),
                  onTap: _onMapTap,
                ),
                children: [
                  TileLayer(
                    urlTemplate:
                        'https://tile.openstreetmap.org/{z}/{x}/{y}.png',
                    userAgentPackageName: 'com.telemetry.mobile',
                  ),
                  const SimpleAttributionWidget(
                    source: Text('OpenStreetMap contributors'),
                  ),
                  // Track polyline
                  if (track.length >= 2)
                    PolylineLayer(
                      polylines: [
                        Polyline(
                          points: track
                              .map((p) => LatLng(p.lat, p.lon))
                              .toList(),
                          strokeWidth: 1.3,
                          color: AppColors.primary.withValues(alpha: 0.7),
                        ),
                      ],
                    ),
                  // Static buses (mustard circle with black border)
                  MarkerLayer(
                    markers: _staticBuses
                        .map((b) => Marker(
                              point: LatLng(b.lat, b.lon),
                              width: 34,
                              height: 34,
                              child: GestureDetector(
                                onTap: () => _showBusInfo(
                                    context, 'Example Transit', b.id),
                                child: Container(
                                  width: 34,
                                  height: 34,
                                  decoration: BoxDecoration(
                                    color: const Color(0xFFC8A415)
                                        .withValues(alpha: 0.9),
                                    shape: BoxShape.circle,
                                    border: Border.all(
                                      color: const Color(0xFF222222),
                                      width: 1.5,
                                    ),
                                  ),
                                  child: const Icon(
                                    Icons.directions_bus,
                                    color: Colors.white,
                                    size: 20,
                                  ),
                                ),
                              ),
                            ))
                        .toList(),
                  ),
                  // Bus marker (our bus)
                  if (currentPos != null)
                    MarkerLayer(
                      markers: [
                        Marker(
                          point: center,
                          width: 48,
                          height: 48,
                          child: GestureDetector(
                            onTap: () => _showBusInfo(
                                context, 'Example Transit', 'DEMO-001'),
                            child: SizedBox(
                              width: 48,
                              height: 48,
                              child: Stack(
                                alignment: Alignment.center,
                                children: [
                                  Icon(
                                    Icons.directions_bus,
                                    color: isAccident
                                        ? Colors.red.shade900
                                        : AppColors.primaryDark,
                                    size: 36,
                                  ),
                                  // Blinking red brake lights
                                  if (isAccident) ...[
                                    Positioned(
                                      bottom: 2,
                                      left: 6,
                                      child: FadeTransition(
                                        opacity: _blinkCtrl,
                                        child: Container(
                                          width: 8,
                                          height: 8,
                                          decoration: BoxDecoration(
                                            color: Colors.red,
                                            shape: BoxShape.circle,
                                            boxShadow: [
                                              BoxShadow(
                                                color: Colors.red
                                                    .withValues(alpha: 0.8),
                                                blurRadius: 6,
                                                spreadRadius: 2,
                                              ),
                                            ],
                                          ),
                                        ),
                                      ),
                                    ),
                                    Positioned(
                                      bottom: 2,
                                      right: 6,
                                      child: FadeTransition(
                                        opacity: _blinkCtrl,
                                        child: Container(
                                          width: 8,
                                          height: 8,
                                          decoration: BoxDecoration(
                                            color: Colors.red,
                                            shape: BoxShape.circle,
                                            boxShadow: [
                                              BoxShadow(
                                                color: Colors.red
                                                    .withValues(alpha: 0.8),
                                                blurRadius: 6,
                                                spreadRadius: 2,
                                              ),
                                            ],
                                          ),
                                        ),
                                      ),
                                    ),
                                  ],
                                ],
                              ),
                            ),
                          ),
                        ),
                      ],
                    ),
                ],
              ),

              // Speed panel
              Positioned(
                top: 8,
                right: 8,
                child: Card(
                  child: Padding(
                    padding: const EdgeInsets.all(8),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.end,
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        if (currentPos != null) ...[
                          Text(
                            Formatters.speed(currentPos.speed),
                            style: Theme.of(context)
                                .textTheme
                                .headlineSmall
                                ?.copyWith(fontWeight: FontWeight.bold),
                          ),
                          Text(
                            'Alt: ${currentPos.alt.toStringAsFixed(0)}m'
                            '  Sats: ${currentPos.sats}',
                            style: Theme.of(context).textTheme.bodySmall,
                          ),
                        ] else
                          const Text('No GPS'),
                        canAsync.when(
                          data: (can) => Padding(
                            padding: const EdgeInsets.only(top: 4),
                            child: Text(
                              '${can.speedKmh.toStringAsFixed(0)}km/h'
                              ' RPM:${can.rpm.toStringAsFixed(0)}'
                              ' BRK:${can.brakePct > 5 ? "ON" : "OFF"}',
                              style: Theme.of(context).textTheme.bodySmall,
                            ),
                          ),
                          loading: SizedBox.shrink,
                          error: (_, __) => const SizedBox.shrink(),
                        ),
                      ],
                    ),
                  ),
                ),
              ),

              // Center on bus button
              Positioned(
                bottom: 16,
                right: 16,
                child: FloatingActionButton.small(
                  onPressed: () {
                    if (currentPos != null) {
                      _mapController.move(center, _mapController.camera.zoom);
                    }
                  },
                  child: const Icon(Icons.my_location),
                ),
              ),
            ],
          ),
        ),
      ],
    );
  }
}
