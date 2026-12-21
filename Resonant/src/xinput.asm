option casemap:none
EXTERN ResolveXInput:PROC

; Cache each Windows entry point in an aligned slot. XInput uses integer
; and pointer arguments; the tail jump leaves any stack arguments in place.
XInputExport MACRO symbol, ordinal
    LOCAL slot, firstCall
    .data
    ALIGN 8
    slot QWORD firstCall

    .code
    symbol PROC
        jmp QWORD PTR [slot]
    symbol ENDP

    firstCall PROC FRAME
        sub rsp, 72
        .allocstack 72
        .endprolog
        mov [rsp+32], rcx
        mov [rsp+40], rdx
        mov [rsp+48], r8
        mov [rsp+56], r9

        mov ecx, ordinal
        call ResolveXInput
        mov [slot], rax

        mov rcx, [rsp+32]
        mov rdx, [rsp+40]
        mov r8, [rsp+48]
        mov r9, [rsp+56]
        add rsp, 72
        jmp QWORD PTR [slot]
    firstCall ENDP
ENDM

XInputExport XInputDllMain, 1
XInputExport XInputGetState, 2
XInputExport XInputSetState, 3
XInputExport XInputGetCapabilities, 4
XInputExport XInputEnable, 5
XInputExport XInputGetBatteryInformation, 7
XInputExport XInputGetKeystroke, 8
XInputExport XInputGetAudioDeviceIds, 10
XInputExport XInput100, 100
XInputExport XInput101, 101
XInputExport XInput102, 102
XInputExport XInput103, 103
XInputExport XInput104, 104
XInputExport XInput108, 108
END
