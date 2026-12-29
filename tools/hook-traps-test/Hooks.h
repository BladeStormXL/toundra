#pragma once

// Stands for the DLL of an extension: compiled apart, its functions unknown to the optimiser.
void HooksPut();
int Seen(int trap);
void Check(const char* trap, bool isSeen);
int Missed();
