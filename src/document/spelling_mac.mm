#include "spelling_system.h"

#import <AppKit/AppKit.h>

namespace SystemSpelling {

bool isAvailable(const QString& _language)
{
    @autoreleasepool {
        NSArray<NSString*>* languages = [[NSSpellChecker sharedSpellChecker] availableLanguages];
        return [languages containsObject:_language.toNSString()];
    }
}

bool accepts(const QString& _word, const QString& _language)
{
    @autoreleasepool {
        NSSpellChecker* checker = [NSSpellChecker sharedSpellChecker];
        const NSRange wrong = [checker checkSpellingOfString:_word.toNSString()
                                                  startingAt:0
                                                    language:_language.toNSString()
                                                        wrap:NO
                                      inSpellDocumentWithTag:0
                                                   wordCount:nullptr];
        return wrong.location == NSNotFound;
    }
}

QStringList guesses(const QString& _word, const QString& _language)
{
    @autoreleasepool {
        QStringList result;
        NSArray<NSString*>* found = [[NSSpellChecker sharedSpellChecker] guessesForWordRange:NSMakeRange(0, NSUInteger(_word.size()))
                                                                                   inString:_word.toNSString()
                                                                                   language:_language.toNSString()
                                                                     inSpellDocumentWithTag:0];
        for (NSString* guess in found) {
            result.append(QString::fromNSString(guess));
        }
        return result;
    }
}

} // namespace SystemSpelling
