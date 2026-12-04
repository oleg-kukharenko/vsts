import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/core/utils/formatters.dart';
import 'package:telemetry_mobile/features/dashboard/providers/dashboard_provider.dart';

class StorageBar extends ConsumerWidget {
  const StorageBar({super.key});

  static const _yellowThreshold = 20.0; // GB
  static const _redThreshold = 23.0; // GB

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final storageAsync = ref.watch(storageProvider);

    return storageAsync.when(
      data: (storage) {
        final total = storage.totalBytes.toDouble();
        if (total <= 0) return const SizedBox.shrink();

        final usedGb = storage.usedBytes / 1073741824;
        final pct = (storage.usedBytes / total).clamp(0.0, 1.0);

        final Color barColor;
        if (usedGb >= _redThreshold) {
          barColor = const Color(0xFFDC3545);
        } else if (usedGb >= _yellowThreshold) {
          barColor = const Color(0xFFFFC107);
        } else {
          barColor = const Color(0xFF198754);
        }

        return Card(
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 4),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Row(
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    Text(
                      'Storage',
                      style: Theme.of(context).textTheme.titleSmall,
                    ),
                    Text(
                      '${Formatters.bytes(storage.usedBytes)}'
                      ' / ${Formatters.bytes(storage.totalBytes)}'
                      ' (${Formatters.bytes(storage.freeBytes)} free)',
                      style: Theme.of(context).textTheme.bodySmall,
                    ),
                  ],
                ),
                const SizedBox(height: 2),
                ClipRRect(
                  borderRadius: BorderRadius.circular(4),
                  child: LinearProgressIndicator(
                    value: pct,
                    minHeight: 10,
                    backgroundColor: Colors.grey.shade300,
                    valueColor: AlwaysStoppedAnimation<Color>(barColor),
                  ),
                ),
              ],
            ),
          ),
        );
      },
      loading: () => const SizedBox.shrink(),
      error: (_, __) => const SizedBox.shrink(),
    );
  }
}
