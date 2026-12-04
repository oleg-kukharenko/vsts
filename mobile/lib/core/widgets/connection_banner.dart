import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/core/constants/app_colors.dart';
import 'package:telemetry_mobile/core/constants/app_strings.dart';
import 'package:telemetry_mobile/domain/models/mqtt_connection_state.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';

class ConnectionBanner extends ConsumerWidget {
  const ConnectionBanner({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final asyncState = ref.watch(connectionStateProvider);

    return asyncState.when(
      data: (state) => switch (state) {
        AppConnected() => const SizedBox.shrink(),
        AppConnecting() => const _Banner(
            color: AppColors.reconnecting,
            text: AppStrings.testing,
          ),
        AppReconnecting(:final attempt) => _Banner(
            color: AppColors.reconnecting,
            text: '${AppStrings.reconnecting} (#$attempt)',
          ),
        AppConnectionError(:final message) => _Banner(
            color: AppColors.disconnected,
            text: message,
          ),
        AppDisconnected() => const _Banner(
            color: AppColors.disconnected,
            text: AppStrings.disconnected,
          ),
      },
      loading: () => const SizedBox.shrink(),
      error: (_, __) => const _Banner(
        color: AppColors.disconnected,
        text: AppStrings.disconnected,
      ),
    );
  }
}

class _Banner extends StatelessWidget {
  const _Banner({required this.color, required this.text});

  final Color color;
  final String text;

  @override
  Widget build(BuildContext context) {
    return Container(
      width: double.infinity,
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 8),
      color: color,
      child: Text(
        text,
        style: const TextStyle(color: Colors.white, fontSize: 13),
        textAlign: TextAlign.center,
      ),
    );
  }
}
