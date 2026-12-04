import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/domain/models/counting_event.dart';
import 'package:telemetry_mobile/domain/models/counting_state.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';

final countingStateProvider = StreamProvider<CountingState>((ref) {
  return ref.watch(mqttServiceProvider).countingState;
});

final countingEventProvider = StreamProvider<CountingEvent>((ref) {
  return ref.watch(mqttServiceProvider).countingEvents;
});

// Events list (last 200 events)
final countingEventsListProvider =
    StateNotifierProvider<CountingEventsListNotifier, List<CountingEvent>>(
  (ref) {
    final notifier = CountingEventsListNotifier();
    ref.listen(countingEventProvider, (_, next) {
      next.whenData(notifier.add);
    });
    return notifier;
  },
);

class CountingEventsListNotifier extends StateNotifier<List<CountingEvent>> {
  CountingEventsListNotifier() : super([]);

  static const _maxEvents = 200;

  void add(CountingEvent event) {
    state = [event, ...state];
    if (state.length > _maxEvents) {
      state = state.sublist(0, _maxEvents);
    }
  }

  void clear() => state = [];
}
