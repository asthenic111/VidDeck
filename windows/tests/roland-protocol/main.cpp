#include <QCoreApplication>
#include <cstdio>
bool runRolandSwitcherTrialRegression();
bool runRolandVr50HdLanRegression();
bool runRolandWinMMOutputRegression();
int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  if (app.arguments().contains("--winmm")) {
    return runRolandWinMMOutputRegression() ? 0 : 1;
  }
  if (app.arguments().contains("--vr50")) return runRolandVr50HdLanRegression() ? 0 : 1;
  return runRolandSwitcherTrialRegression() ? 0 : 1;
}
