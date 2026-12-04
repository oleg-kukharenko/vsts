import 'package:flutter_riverpod/flutter_riverpod.dart';

class FleetSelection {
  final String? operator_;
  final String? busId;
  const FleetSelection({this.operator_, this.busId});

  FleetSelection copyWith({String? operator_, String? busId}) =>
      FleetSelection(
        operator_: operator_ ?? this.operator_,
        busId: busId ?? this.busId,
      );
}

class FleetSelectionNotifier extends StateNotifier<FleetSelection> {
  FleetSelectionNotifier() : super(const FleetSelection());

  static const operators = [
    (name: 'Example Transit', active: true),
    (name: 'Operator B', active: false),
    (name: 'Operator C', active: false),
    (name: 'Operator D', active: false),
  ];

  static const busIds = [
    (id: 'DEMO-001', active: true),
    (id: 'DEMO-002', active: false),
    (id: 'DEMO-003', active: false),
    (id: 'DEMO-004', active: false),
    (id: 'DEMO-005', active: false),
    (id: 'DEMO-006', active: false),
    (id: 'DEMO-007', active: false),
  ];

  void selectOperator(String name) {
    state = state.copyWith(operator_: name);
  }

  void selectBusId(String id) {
    state = state.copyWith(busId: id);
  }
}

final fleetSelectionProvider =
    StateNotifierProvider<FleetSelectionNotifier, FleetSelection>(
  (ref) => FleetSelectionNotifier(),
);
