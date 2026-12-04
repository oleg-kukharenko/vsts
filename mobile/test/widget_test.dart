import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:telemetry_mobile/main.dart';

void main() {
  testWidgets('App renders without crashing', (tester) async {
    await tester.pumpWidget(
      const ProviderScope(child: TelemetryApp()),
    );
    await tester.pump();
    expect(find.text('Telemetry'), findsAny);
  });
}
