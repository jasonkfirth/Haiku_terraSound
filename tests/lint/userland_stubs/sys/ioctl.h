/*
    Project: Haiku Terra Sound offline analysis
    File: ioctl.h
    Purpose: Declare the variadic device-control entry point for syntax checks.
    Responsibilities: Permit probe compilation with the host C runtime headers.
    This file intentionally does NOT validate ioctl numbers or kernel structures.
*/
#ifndef TERRA_LINT_USERLAND_IOCTL_H
#define TERRA_LINT_USERLAND_IOCTL_H
int ioctl(int descriptor, unsigned long request, ...);
#endif
/* end of ioctl.h */
