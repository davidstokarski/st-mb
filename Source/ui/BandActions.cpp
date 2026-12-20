#include "BandActions.h"

namespace stmb
{
// Placeholder: replaced by the display work.
std::vector<BandActions::Gap> BandActions::getGaps() const { return {}; }
std::vector<int> BandActions::getOrder() const { return {}; }
int BandActions::joinedAbove (int) const { return -1; }
int BandActions::joinedBelow (int) const { return -1; }
int BandActions::addBand (float) { return -1; }
void BandActions::removeBand (int) {}
int BandActions::splitBand (int, float) { return -1; }
void BandActions::separate (int) {}
void BandActions::join (int) {}
}
