import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/core/constants/app_colors.dart';
import 'package:telemetry_mobile/core/constants/app_strings.dart';
import 'package:telemetry_mobile/core/utils/formatters.dart';
import 'package:telemetry_mobile/core/widgets/connection_banner.dart';
import 'package:telemetry_mobile/features/counting/providers/counting_provider.dart';
import 'package:telemetry_mobile/features/counting/screens/event_report_screen.dart';
import 'package:telemetry_mobile/features/drm/providers/drm_provider.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:telemetry_mobile/domain/models/drm_log_entry.dart';

class CountingScreen extends ConsumerWidget {
  const CountingScreen({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final stateAsync = ref.watch(countingStateProvider);
    final drmLogs = ref.watch(drmLogListProvider);
    final drmState = ref.watch(drmStateProvider);
    final scenarioAsync = ref.watch(drmScenarioProvider);
    final scenarioCmd = ref.watch(scenarioCommandProvider);
    final theme = Theme.of(context);

    return Column(
      children: [
        const ConnectionBanner(),

        // Bus Context + Scenario (always visible)
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8),
          child: Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              // Bus Context
              Expanded(
                child: drmState.when(
                  data: (state) => Card(
                    child: Padding(
                      padding: const EdgeInsets.all(8),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Text('Bus Context',
                              style: theme.textTheme.titleSmall),
                          const SizedBox(height: 4),
                          _InfoRow('Doors',
                              state.doorsOpen ? 'OPEN' : 'CLOSED',
                              icon: state.doorsOpen
                                  ? Icons.sensor_door
                                  : Icons.door_front_door),
                          _InfoRow('Motion', state.motionState,
                              icon: Icons.directions_bus),
                          _InfoRow('Speed', Formatters.speed(state.speed),
                              icon: Icons.speed),
                          _InfoRow('Incidents', '${state.incidents}',
                              icon: Icons.warning),
                        ],
                      ),
                    ),
                  ),
                  loading: () => const Card(
                    child: SizedBox(
                      height: 80,
                      child: Center(child: CircularProgressIndicator()),
                    ),
                  ),
                  error: (e, _) => Card(
                    child: Padding(
                      padding: const EdgeInsets.all(8),
                      child: Text('$e'),
                    ),
                  ),
                ),
              ),
              // Scenario controls
              Expanded(
                child: Card(
                  child: Padding(
                    padding: const EdgeInsets.all(8),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text('Scenarios',
                            style: theme.textTheme.titleSmall),
                        const SizedBox(height: 4),
                        scenarioAsync.when(
                          data: (scenario) {
                            if (scenario.active) {
                              return Column(
                                children: [
                                  Row(
                                    mainAxisAlignment:
                                        MainAxisAlignment.center,
                                    mainAxisSize: MainAxisSize.min,
                                    children: [
                                      Text(
                                        scenario.scenarioName,
                                        style: theme.textTheme.bodyLarge
                                            ?.copyWith(
                                          fontWeight: FontWeight.bold,
                                        ),
                                      ),
                                      if (scenario.accidentTriggered &&
                                          scenario.scenarioId == 4)
                                        const _BlinkingDot(),
                                    ],
                                  ),
                                  Text(
                                    Formatters.duration(scenario.elapsedS),
                                  ),
                                  const SizedBox(height: 4),
                                  Row(
                                    mainAxisAlignment:
                                        MainAxisAlignment.center,
                                    children: [
                                      SizedBox(
                                        width: 110,
                                        child: FilledButton.icon(
                                          onPressed: () {
                                            scenarioCmd.stopScenario();
                                            ScaffoldMessenger.of(context)
                                                .showSnackBar(
                                              const SnackBar(
                                                content: Text(
                                                    'Stopping scenario...'),
                                              ),
                                            );
                                          },
                                          icon: const Icon(Icons.stop,
                                              size: 16),
                                          label: const Text('Stop'),
                                          style: FilledButton.styleFrom(
                                            backgroundColor: Colors.grey,
                                            foregroundColor: Colors.white,
                                          ),
                                        ),
                                      ),
                                      if (scenario.accidentTriggered &&
                                          scenario.scenarioId == 4) ...[
                                        const SizedBox(width: 8),
                                        SizedBox(
                                          width: 110,
                                          child: FilledButton.icon(
                                            onPressed: () =>
                                                _openEventReport(context),
                                            icon: const Icon(
                                                Icons.description,
                                                size: 16),
                                            label: const Text('Report'),
                                            style: FilledButton.styleFrom(
                                              backgroundColor: Colors.grey,
                                              foregroundColor: Colors.white,
                                            ),
                                          ),
                                        ),
                                      ],
                                    ],
                                  ),
                                ],
                              );
                            }
                            return _scenarioButtons(context, scenarioCmd);
                          },
                          loading: () =>
                              _scenarioButtons(context, scenarioCmd),
                          error: (_, __) =>
                              _scenarioButtons(context, scenarioCmd),
                        ),
                      ],
                    ),
                  ),
                ),
              ),
            ],
          ),
        ),

        // Scenario progress bar
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8),
          child: _ScenarioProgress(ref: ref),
        ),

        const SizedBox(height: 4),

        // Reports button (always visible)
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8),
          child: SizedBox(
            width: double.infinity,
            child: OutlinedButton.icon(
              onPressed: () => _openEventReport(context),
              icon: const Icon(Icons.description, size: 16),
              label: const Text('Reports'),
            ),
          ),
        ),
        const SizedBox(height: 4),

        if (!stateAsync.hasValue)
          Expanded(
            child: Center(
              child: Column(
                mainAxisSize: MainAxisSize.min,
                children: [
                  Icon(
                    Icons.cloud_off,
                    size: 64,
                    color: Colors.grey.shade400,
                  ),
                  const SizedBox(height: 16),
                  Text('No Data', style: theme.textTheme.headlineSmall),
                  const SizedBox(height: 8),
                  Text(
                    'Select a scenario to start counting',
                    style: theme.textTheme.bodyMedium?.copyWith(
                      color: Colors.grey,
                    ),
                    textAlign: TextAlign.center,
                  ),
                ],
              ),
            ),
          ),
        if (stateAsync.hasValue) ...[
          // Static header (does not scroll)
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 8),
            child: Column(
              children: [
                // Small IN / OUT / SALON
                Row(
                  children: [
                    _BigNumber(
                      label: AppStrings.passengersIn,
                      value: stateAsync.value!.totalIn,
                      gt: stateAsync.value!.gtTotalIn,
                      color: AppColors.countIn,
                    ),
                    _BigNumber(
                      label: AppStrings.passengersOut,
                      value: stateAsync.value!.totalOut,
                      gt: stateAsync.value!.gtTotalOut,
                      color: AppColors.countOut,
                    ),
                    _BigNumber(
                      label: AppStrings.salon,
                      value: stateAsync.value!.salonCount,
                      gt: stateAsync.value!.gtSalonCount,
                      color: AppColors.countSalon,
                    ),
                  ],
                ),
                const SizedBox(height: 2),

                // Small Detection / Accuracy gauges
                Row(
                  children: [
                    Expanded(
                      child: _GaugeCard(
                        label: AppStrings.detectionRate,
                        value: stateAsync.value!.detectionRate,
                      ),
                    ),
                    Expanded(
                      child: _GaugeCard(
                        label: AppStrings.accuracy,
                        value: stateAsync.value!.accuracy,
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 2),

                // Stats row
                Card(
                  child: Padding(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 12,
                      vertical: 4,
                    ),
                    child: Row(
                      mainAxisAlignment: MainAxisAlignment.spaceAround,
                      children: [
                        _StatChip(
                          label: 'FPS',
                          value: stateAsync.value!.fps.toStringAsFixed(1),
                        ),
                        _StatChip(
                          label: 'Blobs',
                          value: '${stateAsync.value!.blobCount}',
                        ),
                        _StatChip(
                          label: 'Tracks',
                          value: '${stateAsync.value!.trackCount}',
                        ),
                        _StatChip(
                          label: 'Err I/O',
                          value:
                              '${stateAsync.value!.inError}/${stateAsync.value!.outError}',
                        ),
                      ],
                    ),
                  ),
                ),
              ],
            ),
          ),

          const SizedBox(height: 4),

          // Event Log
          Expanded(
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 8),
              child: _EventLogCard(
                drmLogs: drmLogs,
                theme: theme,
                cleanMessage: _cleanMessage,
              ),
            ),
          ),
          const SizedBox(height: 8),
        ],
      ],
    );
  }

  Widget _scenarioButtons(BuildContext context, ScenarioCommands cmd) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        _ScenarioBtn(AppStrings.scenarioCity, () {
          cmd.startScenario(1);
          ScaffoldMessenger.of(context).showSnackBar(
            const SnackBar(content: Text('Starting City scenario...')),
          );
        }),
        const SizedBox(height: 4),
        _ScenarioBtn(AppStrings.scenarioIncident, () {
          cmd.startScenario(2);
          ScaffoldMessenger.of(context).showSnackBar(
            const SnackBar(content: Text('Starting Incident scenario...')),
          );
        }),
        const SizedBox(height: 4),
        _ScenarioBtn(AppStrings.scenarioRush, () {
          cmd.startScenario(3);
          ScaffoldMessenger.of(context).showSnackBar(
            const SnackBar(content: Text('Starting Rush Hour scenario...')),
          );
        }),
        const SizedBox(height: 4),
        _ScenarioBtn(
          AppStrings.scenarioAccident,
          () {
            cmd.startScenario(4);
            ScaffoldMessenger.of(context).showSnackBar(
              const SnackBar(
                content: Text('Starting Road Accident scenario...'),
              ),
            );
          },
          color: Colors.red,
        ),
      ],
    );
  }

  void _openEventReport(BuildContext context) {
    Navigator.of(context).push(
      MaterialPageRoute(
        builder: (_) => const EventReportScreen(),
      ),
    );
  }

  /// Strip control characters from DRM log messages
  static String _cleanMessage(String msg) {
    final buf = StringBuffer();
    for (final code in msg.runes) {
      if (_isArrow(code)) {
        buf.write('-');
      } else if (code >= 0x20 || code == 0x0A || code == 0x0D || code == 0x09) {
        buf.writeCharCode(code);
      }
    }
    return buf.toString();
  }

  static bool _isArrow(int code) =>
      (code >= 0x2190 && code <= 0x21FF) || // Arrows block
      (code >= 0x25B0 && code <= 0x25C4) || // Geometric shapes (triangles)
      (code >= 0x27A0 && code <= 0x27BF) || // Dingbat arrows
      code == 0x2B05 || code == 0x2B06 || code == 0x2B07; // Misc arrows
}

class _BigNumber extends StatelessWidget {
  const _BigNumber({
    required this.label,
    required this.value,
    required this.gt,
    required this.color,
  });

  final String label;
  final int value;
  final int gt;
  final Color color;

  @override
  Widget build(BuildContext context) {
    final delta = value - gt;

    return Expanded(
      child: Card(
        child: Padding(
          padding: const EdgeInsets.symmetric(vertical: 4, horizontal: 6),
          child: Column(
            children: [
              Text(label, style: TextStyle(color: color, fontSize: 10)),
              Text(
                '$value',
                style: TextStyle(
                  fontSize: 18,
                  fontWeight: FontWeight.bold,
                  color: color,
                ),
              ),
              Text(
                'GT: $gt ${delta != 0 ? "(${delta > 0 ? "+$delta" : "$delta"})" : ""}',
                style: TextStyle(
                  fontSize: 9,
                  color: delta == 0 ? AppColors.success : AppColors.error,
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}

class _GaugeCard extends StatelessWidget {
  const _GaugeCard({required this.label, required this.value});

  final String label;
  final double value;

  @override
  Widget build(BuildContext context) {
    final color = value >= 90
        ? AppColors.success
        : value >= 70
            ? AppColors.warning
            : AppColors.error;

    return Card(
      child: Padding(
        padding: const EdgeInsets.all(6),
        child: Column(
          children: [
            SizedBox(
              width: 40,
              height: 40,
              child: Stack(
                fit: StackFit.expand,
                children: [
                  CircularProgressIndicator(
                    value: value / 100,
                    strokeWidth: 4,
                    backgroundColor: Colors.grey.shade200,
                    valueColor: AlwaysStoppedAnimation(color),
                  ),
                  Center(
                    child: Text(
                      '${value.toStringAsFixed(0)}%',
                      style: TextStyle(
                        fontSize: 10,
                        fontWeight: FontWeight.bold,
                        color: color,
                      ),
                    ),
                  ),
                ],
              ),
            ),
            const SizedBox(height: 4),
            Text(label, style: Theme.of(context).textTheme.labelSmall),
          ],
        ),
      ),
    );
  }
}

class _StatChip extends StatelessWidget {
  const _StatChip({required this.label, required this.value});

  final String label;
  final String value;

  @override
  Widget build(BuildContext context) {
    return Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        Text(
          value,
          style: const TextStyle(fontWeight: FontWeight.bold, fontSize: 14),
        ),
        Text(label, style: Theme.of(context).textTheme.labelSmall),
      ],
    );
  }
}

class _ScenarioProgress extends StatelessWidget {
  const _ScenarioProgress({required this.ref});
  final WidgetRef ref;

  @override
  Widget build(BuildContext context) {
    final scenario = ref.watch(drmScenarioProvider).valueOrNull;
    final name = (scenario != null && scenario.active)
        ? scenario.scenarioName
        : 'No scenario';
    final progress = (scenario != null && scenario.active && scenario.totalSec > 0)
        ? (scenario.elapsedS / scenario.totalSec).clamp(0.0, 1.0)
        : 0.0;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          name,
          style: Theme.of(context).textTheme.bodySmall?.copyWith(
                fontWeight: FontWeight.w600,
              ),
          overflow: TextOverflow.ellipsis,
        ),
        const SizedBox(height: 4),
        ClipRRect(
          borderRadius: BorderRadius.circular(4),
          child: LinearProgressIndicator(
            value: progress,
            minHeight: 8,
            backgroundColor: Colors.grey.shade400,
            valueColor: const AlwaysStoppedAnimation<Color>(
              AppColors.primary,
            ),
          ),
        ),
      ],
    );
  }
}

class _InfoRow extends StatelessWidget {
  const _InfoRow(this.label, this.value, {required this.icon});

  final String label;
  final String value;
  final IconData icon;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 1),
      child: Row(
        children: [
          Icon(icon, size: 14),
          const SizedBox(width: 4),
          Text('$label: ', style: const TextStyle(fontSize: 11)),
          Expanded(
            child: Text(
              value,
              style: const TextStyle(
                fontWeight: FontWeight.bold,
                fontSize: 11,
              ),
              overflow: TextOverflow.ellipsis,
            ),
          ),
        ],
      ),
    );
  }
}

class _BlinkingDot extends StatefulWidget {
  const _BlinkingDot();

  @override
  State<_BlinkingDot> createState() => _BlinkingDotState();
}

class _BlinkingDotState extends State<_BlinkingDot>
    with SingleTickerProviderStateMixin {
  late final AnimationController _ctrl;

  @override
  void initState() {
    super.initState();
    _ctrl = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 800),
    )..repeat(reverse: true);
  }

  @override
  void dispose() {
    _ctrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return FadeTransition(
      opacity: _ctrl,
      child: Container(
        width: 8,
        height: 8,
        margin: const EdgeInsets.only(left: 6),
        decoration: const BoxDecoration(
          color: Colors.red,
          shape: BoxShape.circle,
        ),
      ),
    );
  }
}

class _EventLogCard extends StatelessWidget {
  const _EventLogCard({
    required this.drmLogs,
    required this.theme,
    required this.cleanMessage,
  });

  final List<DrmLogEntry> drmLogs;
  final ThemeData theme;
  final String Function(String) cleanMessage;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(12, 8, 12, 4),
            child: Text('Event Log', style: theme.textTheme.titleSmall),
          ),
          Expanded(
            child: drmLogs.isEmpty
                ? const Center(child: Text('No events yet'))
                : ListView.builder(
                    padding: const EdgeInsets.symmetric(horizontal: 12),
                    itemCount: drmLogs.length,
                    itemBuilder: (context, i) {
                      final log = drmLogs[i];
                      return Padding(
                        padding: const EdgeInsets.symmetric(vertical: 2),
                        child: Row(
                          children: [
                            const Icon(Icons.article,
                                size: 16, color: AppColors.primary),
                            const SizedBox(width: 8),
                            Text(
                              Formatters.timestampMs(log.timestamp),
                              style: theme.textTheme.bodySmall?.copyWith(
                                fontWeight: FontWeight.bold,
                              ),
                            ),
                            const SizedBox(width: 8),
                            Expanded(
                              child: Text(
                                cleanMessage(log.message),
                                style: theme.textTheme.bodySmall,
                                overflow: TextOverflow.ellipsis,
                                maxLines: 2,
                              ),
                            ),
                          ],
                        ),
                      );
                    },
                  ),
          ),
        ],
      ),
    );
  }
}

class _ScenarioBtn extends StatelessWidget {
  const _ScenarioBtn(this.label, this.onPressed, {this.color});

  final String label;
  final VoidCallback onPressed;
  final Color? color;

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      width: double.infinity,
      child: OutlinedButton(
        onPressed: onPressed,
        style: OutlinedButton.styleFrom(
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
          textStyle: const TextStyle(fontSize: 11),
          foregroundColor: color,
          side: color != null ? BorderSide(color: color!) : null,
        ),
        child: Text(label),
      ),
    );
  }
}
