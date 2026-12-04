#pragma once
#include "e32std.h"
struct CBase { virtual ~CBase(){} };
struct CTrapCleanup { static CTrapCleanup* New(){return new CTrapCleanup;} };
struct CActiveScheduler { virtual ~CActiveScheduler(){} virtual void Error(TInt) const {} static void Install(CActiveScheduler*){} static void Start(){} static void Stop(){} };
