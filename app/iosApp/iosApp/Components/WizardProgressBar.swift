import SwiftUI
import SharedLogic

private extension ConfigurationState {
    var displayLabel: String {
        switch self {
        case .CONNECTION: return String(localized: "wizard.progress.step.connect")
        case .AREA_SELECTION: return String(localized: "wizard.progress.step.area")
        case .ROUTE_APPROVAL: return String(localized: "wizard.progress.step.route")
        case .STARTING: return String(localized: "wizard.progress.step.starting")
        case .FLYING: return String(localized: "wizard.progress.step.flying")
        case .FINISHING: return String(localized: "wizard.progress.step.done")
        default: return translationKey
        }
    }
}

struct WizardProgressBar: View {
    let wizardStep: ConfigurationState

    private var steps: [ConfigurationState] {
        ConfigurationState.allCases
            .filter { $0.index >= 0 }
            .sorted { $0.index < $1.index }
    }

    var body: some View {
        let currentIdx = Int(wizardStep.index)
        HStack(alignment: .bottom, spacing: 0) {
            ForEach(Array(steps.enumerated()), id: \.offset) { i, step in
                let idx = Int(step.index)
                VStack(spacing: 4) {
                    HStack(spacing: 0) {
                        if i > 0 {
                            Rectangle()
                                .fill(idx <= currentIdx ? Color.accentColor : Color.secondary.opacity(0.3))
                                .frame(maxWidth: .infinity, maxHeight: 2)
                        } else {
                            Color.clear.frame(maxWidth: .infinity, maxHeight: 2)
                        }

                        stepCircle(index: idx, currentIndex: currentIdx)

                        if i < steps.count - 1 {
                            Rectangle()
                                .fill(idx < currentIdx ? Color.accentColor : Color.secondary.opacity(0.3))
                                .frame(maxWidth: .infinity, maxHeight: 2)
                        } else {
                            Color.clear.frame(maxWidth: .infinity, maxHeight: 2)
                        }
                    }

                    Text(step.displayLabel)
                        .font(.system(size: 9, weight: idx == currentIdx ? .semibold : .regular))
                        .foregroundStyle(idx <= currentIdx ? .primary : .secondary)
                        .multilineTextAlignment(.center)
                }
                .frame(maxWidth: .infinity)
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 10)
        //.background(.bar, ignoresSafeAreaEdges: .bottom)
    }

    @ViewBuilder
    private func stepCircle(index: Int, currentIndex: Int) -> some View {
        ZStack {
            Circle()
                .fill(circleColor(index: index, currentIndex: currentIndex))
                .frame(width: 24, height: 24)
            if index < currentIndex {
                Image(systemName: "checkmark")
                    .font(.system(size: 10, weight: .bold))
                    .foregroundStyle(.white)
            } else {
                Text("\(index + 1)")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundStyle(index == currentIndex ? .white : Color.secondary)
            }
        }
    }

    private func circleColor(index: Int, currentIndex: Int) -> Color {
        if index < currentIndex { return .green }
        if index == currentIndex { return .accentColor }
        return Color(.systemFill)
    }
}

/// Progress bar for the top row of a configuration screen. Hidden on compact
/// width, where `bottomWizardProgressBar(_:)` shows it at the bottom instead.
struct InlineWizardProgressBar: View {
    let wizardStep: ConfigurationState
    @Environment(\.horizontalSizeClass) private var horizontalSizeClass

    var body: some View {
        if horizontalSizeClass != .compact {
            WizardProgressBar(wizardStep: wizardStep)
        }
    }
}

private struct BottomWizardProgressBar: ViewModifier {
    let wizardStep: ConfigurationState
    @Environment(\.horizontalSizeClass) private var horizontalSizeClass

    func body(content: Content) -> some View {
        if horizontalSizeClass == .compact {
            content.safeAreaInset(edge: .bottom, spacing: 0) {
                WizardProgressBar(wizardStep: wizardStep)
                    .background(.bar, ignoresSafeAreaEdges: .bottom)
            }
        } else {
            content
        }
    }
}

extension View {
    /// On compact width (small displays), pins the wizard progress bar to the
    /// bottom of the screen. Pair with `InlineWizardProgressBar` in the top row.
    func bottomWizardProgressBar(_ wizardStep: ConfigurationState) -> some View {
        modifier(BottomWizardProgressBar(wizardStep: wizardStep))
    }
}

#Preview {
    WizardProgressBar(wizardStep: .CONNECTION)
}
