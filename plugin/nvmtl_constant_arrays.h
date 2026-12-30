// The lists of values an MTLFunctionConstantValues holds, read through Metal's own newIndexedConstantArray and
// newNamedConstantArray. Both return an object the caller owns. A call through objc_msgSend hides that from ARC, which
// then retains the result once more and never frees it: every specialized function left its whole list behind.
#ifndef NVMTL_CONSTANT_ARRAYS_H
#define NVMTL_CONSTANT_ARRAYS_H
#import <Foundation/Foundation.h>
#import <objc/message.h>
static inline NSArray *nvmtl_constant_array(id values, NSString *selector) {
    const SEL sel = NSSelectorFromString(selector);
    if (!values || ![values respondsToSelector:sel]) return nil;
    return CFBridgingRelease(((CFTypeRef (*)(id, SEL))objc_msgSend)(values, sel));
}
#endif
