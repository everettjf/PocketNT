// Layout of EXCEPTION_POINTERS for the native ARM64 WOW64 callback.
struct ExceptionPointers {
    void *record;
    void *context;
};

__declspec(dllimport) void Wow64PassExceptionToGuest(struct ExceptionPointers *pointers);
__declspec(dllimport) long NtContinue(void *context, unsigned char test_alert);
__declspec(dllimport) long NtRaiseException(void *record, void *context, unsigned char first_chance);

long PassGuestException(void *record, void *context, unsigned char first_chance) {
    if (!first_chance)
        return NtRaiseException(record, context, first_chance);

    // WOW64 prepares the guest exception dispatcher in the supplied context.
    struct ExceptionPointers pointers = {record, context};
    Wow64PassExceptionToGuest(&pointers);
    return NtContinue(context, 0);
}

// FEX imports this Wine function. Acknowledge the string without printing it.
int __wine_dbg_output(const char *text) {
    int length = 0;
    if (text) {
        while (text[length])
            ++length;
    }
    return length;
}
