#ifndef RUNTIME_BACKTRACE_H
#define RUNTIME_BACKTRACE_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Gets the number of symbols provided from Kotlin to retrace.
 * @return The count of symbols.
 */
int Konan_GetBacktraceSymbolsCount(void);

/**
 * @brief Checks if the given symbol is in the list of symbols provided from Kotlin.
 * This is an optimized call using a hash set for fast lookups.
 * @param symbolName The symbol to check.
 * @return 1 if the symbol is in the list, 0 otherwise.
 */
int Konan_IsBacktraceSymbol(const char *symbolName);

#ifdef __cplusplus
}
#endif

#endif // RUNTIME_BACKTRACE_H