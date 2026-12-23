#import <CommonCrypto/CommonCrypto.h>
#import <CommonCrypto/CommonKeyDerivation.h>
#import <Foundation/Foundation.h>
#import <math.h>
#import <setjmp.h>
#include <math.h>
#include <objc/runtime.h>

static char *w;
static void out(const char *l, const char *s) {
  while (*l)
    *w++ = *l++;
  *w++ = ' ';
  while (s && *s) {
    *w++ = *s == '\n' ? '~' : *s;
    s++;
  }
  *w++ = '\n';
}
#define SAY(l, ...) out(l, [[NSString stringWithFormat:__VA_ARGS__] UTF8String])

@interface Person : NSObject <NSCoding, NSCopying> {
  NSString *_name;
  NSInteger _age;
  double _score;
}
@property(copy) NSString *name;
@property NSInteger age;
@property double score;
@property CGRect box;
@end
@implementation Person
@synthesize name = _name, age = _age, score = _score;
+ (id)name:(NSString *)n age:(NSInteger)a score:(double)s {
  Person *p = [[[self alloc] init] autorelease];
  p.name = n;
  p.age = a;
  p.score = s;
  return p;
}
- (void)encodeWithCoder:(NSCoder *)c {
  [c encodeObject:_name forKey:@"n"];
  [c encodeInteger:_age forKey:@"a"];
  [c encodeDouble:_score forKey:@"s"];
}
- (id)initWithCoder:(NSCoder *)c {
  if ((self = [super init])) {
    _name = [[c decodeObjectForKey:@"n"] copy];
    _age = [c decodeIntegerForKey:@"a"];
    _score = [c decodeDoubleForKey:@"s"];
  }
  return self;
}
- (id)copyWithZone:(NSZone *)z { return [self retain]; }
- (NSString *)description { return [NSString stringWithFormat:@"<%@ %ld %g>", _name, (long)_age, _score]; }
- (BOOL)isEqual:(id)o { return [o isKindOfClass:[Person class]] && [[o name] isEqual:_name]; }
- (NSUInteger)hash { return [_name hash]; }
- (void)dealloc {
  [_name release];
  [super dealloc];
}
@end

@interface Watcher : NSObject
@end
@implementation Watcher
- (void)observeValueForKeyPath:(NSString *)k ofObject:(id)o change:(NSDictionary *)c context:(void *)x {
  SAY("kvo", @"%@ %@ -> %@", k, c[NSKeyValueChangeOldKey], c[NSKeyValueChangeNewKey]);
}
- (void)note:(NSNotification *)n { SAY("note", @"%@ %@", n.name, n.userInfo); }
@end

@interface Proxy : NSObject
@end
@implementation Proxy
- (NSMethodSignature *)methodSignatureForSelector:(SEL)s {
  if (s == @selector(mix:and:with:))
    return [NSMethodSignature signatureWithObjCTypes:"d44@0:8i16d20q28{CGPoint=dd}36"];
  return [super methodSignatureForSelector:s];
}
- (void)forwardInvocation:(NSInvocation *)v {
  int a;
  double b;
  long long c;
  [v getArgument:&a atIndex:2];
  [v getArgument:&b atIndex:3];
  [v getArgument:&c atIndex:4];
  double r = a + b + c;
  SAY("forwarded", @"%@ %d %g %lld", NSStringFromSelector(v.selector), a, b, c);
  [v setReturnValue:&r];
}
@end
@interface NSObject (Mix)
- (double)mix:(int)a and:(double)b with:(long long)c;
@end

static void strings(void) {
  NSString *s = @"The quick brown fox";
  SAY("length", @"%lu %C", (unsigned long)s.length, [s characterAtIndex:4]);
  SAY("upper", @"%@ %@ %@", s.uppercaseString, s.lowercaseString, s.capitalizedString);
  SAY("range", @"%@ %@", NSStringFromRange([s rangeOfString:@"quick"]), NSStringFromRange([s rangeOfString:@"FOX" options:NSCaseInsensitiveSearch]));
  SAY("sub", @"%@|%@|%@", [s substringToIndex:3], [s substringFromIndex:16], [s substringWithRange:NSMakeRange(4, 5)]);
  SAY("split", @"%@", [[s componentsSeparatedByString:@" "] componentsJoinedByString:@"+"]);
  SAY("replace", @"%@", [s stringByReplacingOccurrencesOfString:@"quick" withString:@"slow"]);
  SAY("trim", @"[%@]", [@"  \t pad \n" stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]);
  SAY("compare", @"%ld %ld %ld", (long)[@"a" compare:@"b"], (long)[@"file10" compare:@"file9" options:NSNumericSearch], (long)[@"straße" caseInsensitiveCompare:@"STRASSE"]);
  SAY("values", @"%d %g %lld %d", [@"42abc" intValue], [@"2.5e3" doubleValue], [@"-9007199254740993" longLongValue], [@"yes" boolValue]);
  SAY("path", @"%@ %@ %@ %@", [@"/a/b/c.txt" lastPathComponent], [@"/a/b/c.txt" pathExtension], [@"/a/b/c.txt" stringByDeletingLastPathComponent], [@"/a//b" stringByAppendingPathComponent:@"d"]);
  NSMutableString *m = [NSMutableString stringWithString:@"abc"];
  [m appendFormat:@"-%05d-%x-%o", 42, 255, 8];
  [m insertString:@"__" atIndex:1];
  [m deleteCharactersInRange:NSMakeRange(0, 1)];
  SAY("mutable", @"%@", m);
  SAY("unicode", @"%@ %lu %lu", @"héllo \u4e16\u754c \U0001F600", (unsigned long)[@"\U0001F600é" length], (unsigned long)[@"\U0001F600é" lengthOfBytesUsingEncoding:NSUTF8StringEncoding]);
  SAY("normal", @"%lu %lu %d", (unsigned long)[@"é" decomposedStringWithCanonicalMapping].length, (unsigned long)[@"e\u0301" precomposedStringWithCanonicalMapping].length, [@"é" compare:@"e\u0301"] == 0);
  SAY("fold", @"%@", [@"ÀÉÎõü" stringByFoldingWithOptions:NSDiacriticInsensitiveSearch locale:nil]);
  SAY("percent", @"%@ %@", [@"a b&c/é" stringByAddingPercentEncodingWithAllowedCharacters:[NSCharacterSet URLQueryAllowedCharacterSet]], [@"a%20b" stringByRemovingPercentEncoding]);
  SAY("format", @"%5.2f|%-8s|%+d|%e|%G|%c|%%|%p|%08.3f|%lu|%hhd|%a", 3.14159, "ab", 7, 12345.678, 0.0001, 'z', (void *)0x1234, -2.5, ~0ul, 300, 1.5);
  SAY("order", @"%2$@ %1$@", @"one", @"two");
  SAY("floats", @"%.17g %.3g %g %g %g %.0f", 0.1, 1e100, INFINITY, NAN, -0.0, 2.5);
  SAY("hash", @"%lu %lu", (unsigned long)s.hash, (unsigned long)[@"" hash]);
  SAY("utf16", @"%@", [[NSString alloc] initWithData:[@"hé" dataUsingEncoding:NSUTF16StringEncoding] encoding:NSUTF16StringEncoding]);
  SAY("latin", @"%@ %@", [@"é" dataUsingEncoding:NSISOLatin1StringEncoding], [@"日本" dataUsingEncoding:NSShiftJISStringEncoding]);
}

static void collections(void) {
  NSArray *a = @[ @5, @3, @9, @1, @7 ];
  SAY("sorted", @"%@", [[a sortedArrayUsingSelector:@selector(compare:)] componentsJoinedByString:@","]);
  SAY("block sort", @"%@", [[a sortedArrayUsingComparator:^(id x, id y) { return [y compare:x]; }] componentsJoinedByString:@","]);
  NSMutableArray *m = [NSMutableArray array];
  for (int i = 0; i < 300; i++)
    [m addObject:@((i * 7919) % 1009)];
  [m sortUsingSelector:@selector(compare:)];
  SAY("big sort", @"%@ %@ %@", m[0], m[150], m[299]);
  [m removeObjectsInRange:NSMakeRange(5, 290)];
  [m insertObject:@"x" atIndex:2];
  [m exchangeObjectAtIndex:0 withObjectAtIndex:3];
  SAY("edited", @"%@", [m componentsJoinedByString:@","]);
  NSMutableDictionary *d = [NSMutableDictionary dictionary];
  for (int i = 0; i < 200; i++)
    d[[NSString stringWithFormat:@"key%d", i]] = @(i * i);
  [d removeObjectForKey:@"key7"];
  SAY("dictionary", @"%lu %@ %@", (unsigned long)d.count, d[@"key12"], d[@"key7"]);
  SAY("keys", @"%@", [[[d allKeysForObject:@144] arrayByAddingObject:@"z"] componentsJoinedByString:@","]);
  int t = 0;
  for (NSString *k in d)
    t += [d[k] intValue];
  SAY("fast", @"%d", t);
  NSDictionary *q = @{@"b" : @[ @1, @2.5, @YES ], @"a" : @{@"x" : [NSNull null]}, @"c" : @"text \"q\" é"};
  SAY("description", @"%@", q);
  NSMutableSet *s = [NSMutableSet setWithArray:@[ @"a", @"b", @"c" ]];
  [s intersectSet:[NSSet setWithArray:@[ @"b", @"c", @"d" ]]];
  SAY("set", @"%lu %d %d", (unsigned long)s.count, [s containsObject:@"a"], [s containsObject:@"b"]);
  NSOrderedSet *o = [NSOrderedSet orderedSetWithArray:@[ @3, @1, @3, @2 ]];
  SAY("ordered", @"%@", [o.array componentsJoinedByString:@","]);
  NSMutableIndexSet *x = [NSMutableIndexSet indexSetWithIndexesInRange:NSMakeRange(2, 5)];
  [x addIndex:20];
  [x removeIndex:4];
  SAY("indexes", @"%lu %lu %lu", (unsigned long)x.count, (unsigned long)x.lastIndex, (unsigned long)[x indexGreaterThanIndex:3]);
  NSCountedSet *c = [NSCountedSet setWithArray:@[ @"p", @"p", @"q" ]];
  SAY("counted", @"%lu %lu", (unsigned long)[c countForObject:@"p"], (unsigned long)[c countForObject:@"q"]);
  NSMapTable *mt = [NSMapTable strongToStrongObjectsMapTable];
  [mt setObject:@"v" forKey:@"k"];
  SAY("map", @"%@", [mt objectForKey:@"k"]);
  NSCache *ca = [[[NSCache alloc] init] autorelease];
  [ca setObject:@"cached" forKey:@"k"];
  SAY("cache", @"%@", [ca objectForKey:@"k"]);
  SAY("filter", @"%@", [[a objectsAtIndexes:[a indexesOfObjectsPassingTest:^(id v, NSUInteger i, BOOL *z) { return (BOOL)([v intValue] > 4); }]] componentsJoinedByString:@","]);
}

static void numbers(void) {
  SAY("numbers", @"%@ %@ %@ %@ %@ %@", @1, @-5000000000ll, @3.75, @YES, @1.5f, @(ULLONG_MAX));
  SAY("types", @"%s %s %s %s", [@1 objCType], [@1.0 objCType], [@1ll objCType], [@'c' objCType]);
  SAY("equal", @"%d %d %ld", [@1 isEqual:@1.0], [@2 isEqualToNumber:@3], (long)[@1.5 compare:@2]);
  NSDecimalNumber *a = [NSDecimalNumber decimalNumberWithString:@"123456789.987654321"], *b = [NSDecimalNumber decimalNumberWithString:@"0.000000003"];
  SAY("decimal", @"%@ %@ %@", [a decimalNumberByAdding:b], [a decimalNumberByMultiplyingBy:b], [a decimalNumberByDividingBy:b]);
  SAY("maths", @"%.15g %.15g %.15g %.15g %.15g", sin(1.0), pow(2.0, 0.5), exp(1.5), log(10.0), atan2(1.0, 2.0));
  SAY("rounding", @"%g %g %g %g %g %g", floor(-2.5), ceil(2.1), round(2.5), rint(2.5), trunc(-2.7), fmod(7.5, 2));
  SAY("integers", @"%lld %llu %d %d", 1234567890123456789ll / 987654321, 0xFFFFFFFFFFFFFFFFull % 1000007, -17 / 5, -17 % 5);
  NSNumberFormatter *f = [[[NSNumberFormatter alloc] init] autorelease];
  f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US"];
  f.numberStyle = NSNumberFormatterDecimalStyle;
  SAY("formatter", @"%@ %@", [f stringFromNumber:@1234567.891], [f numberFromString:@"9,876.5"]);
  f.numberStyle = NSNumberFormatterCurrencyStyle;
  SAY("currency", @"%@", [f stringFromNumber:@1234.5]);
  f.numberStyle = NSNumberFormatterSpellOutStyle;
  SAY("spelled", @"%@", [f stringFromNumber:@321]);
  SAY("bytes", @"%@", [NSByteCountFormatter stringFromByteCount:123456789 countStyle:NSByteCountFormatterCountStyleFile]);
  SAY("geometry", @"%@ %@", NSStringFromRange(NSUnionRange(NSMakeRange(1, 3), NSMakeRange(6, 2))), [NSValue valueWithRange:NSMakeRange(3, 4)]);
}

static void dates(void) {
  NSDate *d = [NSDate dateWithTimeIntervalSince1970:1500000000];
  SAY("date", @"%@ %.0f", d, d.timeIntervalSinceReferenceDate);
  NSCalendar *c = [NSCalendar calendarWithIdentifier:NSCalendarIdentifierGregorian];
  c.timeZone = [NSTimeZone timeZoneForSecondsFromGMT:0];
  NSDateComponents *p = [c components:NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay | NSCalendarUnitWeekday | NSCalendarUnitHour fromDate:d];
  SAY("components", @"%ld-%ld-%ld %ld %ld", (long)p.year, (long)p.month, (long)p.day, (long)p.weekday, (long)p.hour);
  SAY("next month", @"%@", [c dateByAddingUnit:NSCalendarUnitMonth value:7 toDate:d options:0]);
  NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];
  f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
  f.timeZone = [NSTimeZone timeZoneWithName:@"America/New_York"];
  f.dateFormat = @"EEEE, d MMM yyyy HH:mm:ss zzz";
  SAY("formatted", @"%@", [f stringFromDate:d]);
  f.dateFormat = @"yyyy-MM-dd'T'HH:mm:ssZ";
  SAY("parsed", @"%@", [f dateFromString:@"2017-09-19T10:00:00-0700"]);
  NSISO8601DateFormatter *i = [[[NSISO8601DateFormatter alloc] init] autorelease];
  SAY("iso", @"%@", [i stringFromDate:d]);
}

static void data(void) {
  id o = @{@"name" : @"iPhone 5c", @"list" : @[ @1, @2.5, @-3, @YES, [NSNull null] ], @"nested" : @{@"k" : @"v \u00e9 \n"}};
  NSError *e = nil;
  NSData *j = [NSJSONSerialization dataWithJSONObject:o options:NSJSONWritingSortedKeys error:&e];
  SAY("json", @"%@ %@", [[[NSString alloc] initWithData:j encoding:NSUTF8StringEncoding] autorelease], e);
  id r = [NSJSONSerialization JSONObjectWithData:j options:0 error:&e];
  SAY("json back", @"%d", [r isEqual:o]);
  r = [NSJSONSerialization JSONObjectWithData:[@"{\"a\": [1, 2,, 3]}" dataUsingEncoding:NSUTF8StringEncoding] options:0 error:&e];
  SAY("json bad", @"%@ %ld %@", r, (long)e.code, e.domain);
  id pl = @{@"d" : [NSDate dateWithTimeIntervalSince1970:1500000000], @"n" : @42, @"b" : [NSData dataWithBytes:"\1\2\3" length:3], @"s" : @[ @"x", @"y" ]};
  for (int k = 0; k < 2; k++) {
    NSData *x = [NSPropertyListSerialization dataWithPropertyList:pl format:k ? NSPropertyListBinaryFormat_v1_0 : NSPropertyListXMLFormat_v1_0 options:0 error:&e];
    id y = [NSPropertyListSerialization propertyListWithData:x options:0 format:0 error:&e];
    SAY(k ? "binary plist" : "xml plist", @"%lu %d", (unsigned long)x.length, [y isEqual:pl]);
    if (!k)
      SAY("xml", @"%@", [[[NSString alloc] initWithData:x encoding:NSUTF8StringEncoding] autorelease]);
  }
  NSData *z = [@"hello base64 world" dataUsingEncoding:NSUTF8StringEncoding];
  NSString *b = [z base64EncodedStringWithOptions:0];
  SAY("base64", @"%@ %d", b, [[[[NSData alloc] initWithBase64EncodedString:b options:0] autorelease] isEqual:z]);
  SAY("data", @"%@ %@", z, [z subdataWithRange:NSMakeRange(6, 4)]);
  NSArray *people = @[ [Person name:@"Ann" age:30 score:1.5], [Person name:@"Bob" age:25 score:2.5], [Person name:@"Cy" age:35 score:0.5] ];
  NSData *ar = [NSKeyedArchiver archivedDataWithRootObject:people];
  SAY("archive", @"%lu %@", (unsigned long)ar.length, [[NSKeyedUnarchiver unarchiveObjectWithData:ar] componentsJoinedByString:@" "]);
  SAY("descriptors", @"%@", [[people sortedArrayUsingDescriptors:@[ [NSSortDescriptor sortDescriptorWithKey:@"age" ascending:NO] ]] componentsJoinedByString:@" "]);
  SAY("predicate", @"%@", [[people filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"age > 26 AND name BEGINSWITH 'A' OR score < %f", 1.0]] componentsJoinedByString:@" "]);
  SAY("expression", @"%@", [[NSExpression expressionWithFormat:@"2 * (3 + 4) - 1"] expressionValueWithObject:nil context:nil]);
  SAY("collect", @"%@ %@ %@", [people valueForKeyPath:@"@avg.age"], [people valueForKeyPath:@"@max.score"], [[people valueForKey:@"name"] componentsJoinedByString:@","]);
}

static void patterns(void) {
  NSError *e = nil;
  NSRegularExpression *r = [NSRegularExpression regularExpressionWithPattern:@"(\\w+)@(\\w+)\\.com" options:NSRegularExpressionCaseInsensitive error:&e];
  NSString *s = @"mail bob@site.com and AMY@Home.COM now";
  for (NSTextCheckingResult *m in [r matchesInString:s options:0 range:NSMakeRange(0, s.length)])
    SAY("match", @"%@ %@ %@", NSStringFromRange(m.range), [s substringWithRange:[m rangeAtIndex:1]], [s substringWithRange:[m rangeAtIndex:2]]);
  SAY("template", @"%@", [r stringByReplacingMatchesInString:s options:0 range:NSMakeRange(0, s.length) withTemplate:@"<$2:$1>"]);
  r = [NSRegularExpression regularExpressionWithPattern:@"(unclosed" options:0 error:&e];
  SAY("bad pattern", @"%@ %ld", r, (long)e.code);
  NSScanner *c = [NSScanner scannerWithString:@"12 apples 3.5 kg 0x1F"];
  int i;
  double d;
  unsigned h;
  NSString *q = nil;
  [c scanInt:&i];
  [c scanUpToCharactersFromSet:[NSCharacterSet decimalDigitCharacterSet] intoString:&q];
  [c scanDouble:&d];
  [c scanString:@"kg" intoString:nil];
  [c scanHexInt:&h];
  SAY("scanner", @"%d [%@] %g %u %d", i, q, d, h, c.atEnd);
  NSURL *u = [NSURL URLWithString:@"https://user:pw@example.com:8080/a/b.html?x=1&y=2#frag"];
  SAY("url", @"%@ %@ %@ %@ %@ %@ %@", u.scheme, u.host, u.port, u.path, u.query, u.fragment, u.user);
  SAY("relative", @"%@", [[NSURL URLWithString:@"../c?d" relativeToURL:u] absoluteString]);
  NSURLComponents *k = [NSURLComponents componentsWithString:@"http://h/p"];
  k.queryItems = @[ [NSURLQueryItem queryItemWithName:@"q" value:@"a b"] ];
  SAY("url parts", @"%@", k.string);
  SAY("uuid", @"%@", [[[[NSUUID alloc] initWithUUIDString:@"E621E1F8-C36C-495A-93FC-0C247A3E6E5F"] autorelease] UUIDString]);
}

static void runtime(void) {
  Person *p = [Person name:@"Dee" age:40 score:3];
  Watcher *o = [[[Watcher alloc] init] autorelease];
  [p addObserver:o forKeyPath:@"age" options:NSKeyValueObservingOptionOld | NSKeyValueObservingOptionNew context:0];
  p.age = 41;
  [p setValue:@42 forKey:@"age"];
  [p removeObserver:o forKeyPath:@"age"];
  [p setValue:@7 forKey:@"score"];
  SAY("kvc", @"%@ %@ %@", [p valueForKey:@"score"], [p valueForKeyPath:@"name.length"], p);
  NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
  [c addObserver:o selector:@selector(note:) name:@"ping" object:nil];
  [c postNotificationName:@"ping" object:nil userInfo:@{@"k" : @1}];
  [c removeObserver:o];
  [c postNotificationName:@"ping" object:nil];
  @try {
    [@[] objectAtIndex:3];
  } @catch (NSException *e) {
    SAY("caught", @"%@ | %@", e.name, e.reason);
  } @finally {
    SAY("finally", @"ran");
  }
  @try {
    [(id)p nothingLikeThis];
  } @catch (NSException *e) {
    SAY("unknown selector", @"%@ %d", e.name, (int)[e.reason hasPrefix:@"-[Person nothingLikeThis]: unrecognized selector"]);
  }
  @try {
    [p setValue:@1 forKey:@"nokey"];
  } @catch (NSException *e) {
    SAY("bad key", @"%@", e.name);
  }
  @try {
    [NSException raise:@"Mine" format:@"code %d", 9];
  } @catch (id e) {
    SAY("mine", @"%@", e);
  }
  NSMethodSignature *g = [NSString instanceMethodSignatureForSelector:@selector(substringWithRange:)];
  NSInvocation *v = [NSInvocation invocationWithMethodSignature:g];
  NSRange r = {1, 3};
  id ret = nil;
  v.selector = @selector(substringWithRange:);
  [v setArgument:&r atIndex:2];
  [v invokeWithTarget:@"abcdef"];
  [v getReturnValue:&ret];
  SAY("invocation", @"%@ %lu", ret, (unsigned long)g.numberOfArguments);
  Proxy *x = [[[Proxy alloc] init] autorelease];
  SAY("forward", @"%g", [x mix:3 and:0.25 with:1ll << 33]);
  SAY("perform", @"%@", [@"abc" performSelector:@selector(stringByAppendingString:) withObject:@"def"]);
  NSUndoManager *n = [[[NSUndoManager alloc] init] autorelease];
  n.groupsByEvent = NO;
  [n beginUndoGrouping];
  [[n prepareWithInvocationTarget:p] setAge:1];
  [n endUndoGrouping];
  [n undo];
  SAY("undo", @"%ld", (long)p.age);
}

static void queues(void) {
  dispatch_queue_t q = dispatch_queue_create("q", 0);
  __block int n = 0;
  for (int i = 0; i < 10; i++)
    dispatch_sync(q, ^{ n += i; });
  static dispatch_once_t once;
  for (int i = 0; i < 3; i++)
    dispatch_once(&once, ^{ n += 100; });
  SAY("sync", @"%d", n);
  SAY("defaults", @"%@", [NSThread isMainThread] ? @"main" : @"other");
  NSOperationQueue *m = [NSOperationQueue mainQueue];
  SAY("main queue", @"%@ %ld", m.name, (long)m.maxConcurrentOperationCount);
  [@"locked" retain];
  @synchronized(m) {
    SAY("synchronized", @"yes");
  }
  NSRecursiveLock *l = [[[NSRecursiveLock alloc] init] autorelease];
  [l lock];
  [l lock];
  SAY("lock", @"%d", [l tryLock]);
  [l unlock];
  [l unlock];
  [l unlock];
}

static void files(void) {
  NSFileManager *f = [NSFileManager defaultManager];
  SAY("exists", @"%d %d", [f fileExistsAtPath:@"/System/Library/CoreServices/SystemVersion.plist"], [f fileExistsAtPath:@"/nope"]);
  NSDictionary *d = [NSDictionary dictionaryWithContentsOfFile:@"/System/Library/CoreServices/SystemVersion.plist"];
  SAY("version", @"%@ %@", d[@"ProductVersion"], d[@"ProductBuildVersion"]);
  SAY("bundle", @"%@", [[NSBundle bundleForClass:[NSString class]] bundleIdentifier]);
  SAY("process", @"%@ %@", [[NSProcessInfo processInfo] processName], [[NSProcessInfo processInfo] operatingSystemVersionString]);
  NSString *h = NSTemporaryDirectory(), *a = [h stringByAppendingPathComponent:@"box/inner"], *b = [a stringByAppendingPathComponent:@"note.txt"];
  SAY("make", @"%d %@", [f createDirectoryAtPath:a withIntermediateDirectories:YES attributes:nil error:nil], h);
  NSError *e = nil;
  SAY("write", @"%d %@", [@"first line~é" writeToFile:b atomically:NO encoding:4 error:&e], e);
  SAY("plain", @"%d", [@{@"k" : @[ @1, @2.5, @"x" ]} writeToFile:[a stringByAppendingPathComponent:@"d.plist"] atomically:NO]);
  SAY("read", @"%@ %@", [NSString stringWithContentsOfFile:b encoding:4 error:nil], [[NSDictionary dictionaryWithContentsOfFile:[a stringByAppendingPathComponent:@"d.plist"]][@"k"] componentsJoinedByString:@"/"]);
  SAY("list", @"%@", [[[f contentsOfDirectoryAtPath:a error:nil] sortedArrayUsingSelector:@selector(compare:)] componentsJoinedByString:@" "]);
  SAY("move", @"%d", [f moveItemAtPath:b toPath:[h stringByAppendingPathComponent:@"box/moved"] error:&e]);
  SAY("walk", @"%@", [[[f subpathsAtPath:h] sortedArrayUsingSelector:@selector(compare:)] componentsJoinedByString:@" "]);
  SAY("size", @"%@", [f attributesOfItemAtPath:[h stringByAppendingPathComponent:@"box/moved"] error:nil][NSFileSize]);
  SAY("mapped", @"%lu", (unsigned long)[[NSData dataWithContentsOfFile:[h stringByAppendingPathComponent:@"box/moved"] options:NSDataReadingMappedAlways error:nil] length]);
  NSFileHandle *w = [NSFileHandle fileHandleForUpdatingAtPath:[h stringByAppendingPathComponent:@"box/moved"]];
  [w seekToEndOfFile];
  [w writeData:[@"+more" dataUsingEncoding:4]];
  [w seekToFileOffset:6];
  SAY("handle", @"%@", [[[NSString alloc] initWithData:[w readDataToEndOfFile] encoding:4] autorelease]);
  [w closeFile];
  SAY("remove", @"%d %d", [f removeItemAtPath:[h stringByAppendingPathComponent:@"box"] error:&e], [f fileExistsAtPath:a]);
  SAY("missing", @"%@", [NSData dataWithContentsOfFile:@"/tmp/nope" options:0 error:&e] ?: (id)@(e.code));
  NSUserDefaults *u = [NSUserDefaults standardUserDefaults];
  [u registerDefaults:@{@"x" : @3}];
  SAY("defaults", @"%ld", (long)[u integerForKey:@"x"]);
}

static dispatch_time_t in(double s) { return dispatch_time(DISPATCH_TIME_NOW, (int64_t)(s * NSEC_PER_SEC)); }

static void async(void) {
  dispatch_queue_t q = dispatch_queue_create("serial", 0), g = dispatch_get_global_queue(0, 0);
  NSMutableArray *a = [NSMutableArray array];
  dispatch_semaphore_t s = dispatch_semaphore_create(0);
  for (int i = 0; i < 20; i++)
    dispatch_async(q, ^{ [a addObject:@(i * i)]; });
  dispatch_async(q, ^{ dispatch_semaphore_signal(s); });
  SAY("serial", @"%ld", dispatch_semaphore_wait(s, in(5)));
  SAY("order", @"%@", [a componentsJoinedByString:@","]);
  dispatch_group_t r = dispatch_group_create();
  __block int32_t n = 0;
  for (int i = 1; i <= 50; i++)
    dispatch_group_async(r, g, ^{ __sync_fetch_and_add(&n, i); });
  dispatch_group_notify(r, q, ^{ [a addObject:@"notified"]; dispatch_semaphore_signal(s); });
  SAY("group", @"%ld %d", dispatch_group_wait(r, in(5)), n);
  SAY("notify", @"%ld %@", dispatch_semaphore_wait(s, in(5)), a.lastObject);
  SAY("timeout", @"%d", dispatch_semaphore_wait(s, in(0.01)) != 0);
  CFAbsoluteTime t = CFAbsoluteTimeGetCurrent();
  dispatch_after(in(0.05), g, ^{ dispatch_semaphore_signal(s); });
  SAY("after", @"%ld %d", dispatch_semaphore_wait(s, in(5)), CFAbsoluteTimeGetCurrent() - t >= 0.049);
  dispatch_queue_t c = dispatch_queue_create("wide", DISPATCH_QUEUE_CONCURRENT);
  __block int64_t v = 0;
  for (int i = 0; i < 8; i++)
    dispatch_async(c, ^{ __sync_fetch_and_add(&v, 1ll << 33); });
  dispatch_barrier_async(c, ^{ v = v * 2 + 1; });
  dispatch_barrier_sync(c, ^{ v += 4; });
  SAY("barrier", @"%lld", v);
  int32_t *z = calloc(64, 4);
  dispatch_apply(64, g, ^(size_t i) { z[i] = (int)(i * 3); });
  int sum = 0;
  for (int i = 0; i < 64; i++)
    sum += z[i];
  free(z);
  SAY("apply", @"%d", sum);
  __block int fired = 0;
  dispatch_source_t o = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, q);
  dispatch_source_set_timer(o, in(0.01), 10 * NSEC_PER_MSEC, 0);
  dispatch_source_set_event_handler(o, ^{
    if (++fired == 3)
      dispatch_source_cancel(o);
  });
  dispatch_source_set_cancel_handler(o, ^{ dispatch_semaphore_signal(s); });
  dispatch_resume(o);
  SAY("timer", @"%ld %d", dispatch_semaphore_wait(s, in(5)), fired);
  static char key;
  dispatch_queue_set_specific(q, &key, @"mark", 0);
  __block id got = nil;
  dispatch_sync(q, ^{ got = dispatch_get_specific(&key); });
  SAY("specific", @"%@ %s", got, dispatch_queue_get_label(q));
  __block NSString *e = nil;
  dispatch_sync(q, ^{
    @try {
      [NSException raise:@"Inner" format:@"in a block"];
    } @catch (NSException *x) {
      e = [x.reason copy];
    }
  });
  SAY("block throw", @"%@", e);
}

@interface Work : NSObject {
@public
  NSLock *lock;
  NSCondition *cond;
  NSConditionLock *step;
  int count, done;
  NSMutableArray *log;
}
@end
@implementation Work
- (void)spin:(NSNumber *)k {
  @autoreleasepool {
    for (int i = 0; i < 25; i++) {
      [lock lock];
      int c = count;
      if (i % 5 == 0)
        [NSThread sleepForTimeInterval:0.0005];
      count = c + k.intValue;
      [lock unlock];
    }
    @synchronized(self) {
      [NSThread sleepForTimeInterval:0.0005];
      [log addObject:k];
    }
    [cond lock];
    done++;
    [cond signal];
    [cond unlock];
  }
}
- (void)second {
  @autoreleasepool {
    [step lockWhenCondition:2];
    [log addObject:@"second"];
    [step unlockWithCondition:3];
  }
}
- (void)tick:(NSTimer *)t {
  if (++count == 3)
    [t invalidate];
}
- (void)late:(id)x {
  [log addObject:x];
}
@end

static void threads(void) {
  Work *k = [[[Work alloc] init] autorelease];
  k->lock = [[[NSLock alloc] init] autorelease];
  k->cond = [[[NSCondition alloc] init] autorelease];
  k->step = [[[NSConditionLock alloc] initWithCondition:1] autorelease];
  k->log = [NSMutableArray array];
  for (int i = 1; i <= 4; i++)
    [NSThread detachNewThreadSelector:@selector(spin:) toTarget:k withObject:@(i)];
  [k->cond lock];
  while (k->done < 4)
    [k->cond wait];
  [k->cond unlock];
  SAY("threads", @"%d %@", k->count, [[k->log sortedArrayUsingSelector:@selector(compare:)] componentsJoinedByString:@" "]);
  [k->log removeAllObjects];
  [NSThread detachNewThreadSelector:@selector(second) toTarget:k withObject:nil];
  [k->step lockWhenCondition:1];
  [k->log addObject:@"first"];
  [k->step unlockWithCondition:2];
  [k->step lockWhenCondition:3];
  [k->step unlock];
  SAY("condition lock", @"%@", [k->log componentsJoinedByString:@" "]);
  NSOperationQueue *q = [[[NSOperationQueue alloc] init] autorelease];
  q.maxConcurrentOperationCount = 2;
  __block int32_t n = 0;
  NSBlockOperation *a = [NSBlockOperation blockOperationWithBlock:^{ __sync_fetch_and_add(&n, 5); }];
  NSBlockOperation *b = [NSBlockOperation blockOperationWithBlock:^{ n *= 10; }];
  NSBlockOperation *c = [NSBlockOperation blockOperationWithBlock:^{ n += 1; }];
  [b addDependency:a];
  [c addDependency:b];
  [q addOperations:@[ c, b, a ] waitUntilFinished:YES];
  for (int i = 0; i < 10; i++)
    [q addOperationWithBlock:^{ __sync_fetch_and_add(&n, 100); }];
  [q waitUntilAllOperationsAreFinished];
  SAY("operations", @"%d %d", n, c.isFinished);
  k->count = 0;
  [k->log removeAllObjects];
  [NSTimer scheduledTimerWithTimeInterval:0.01 target:k selector:@selector(tick:) userInfo:nil repeats:YES];
  [k performSelector:@selector(late:) withObject:@"late" afterDelay:0.02];
  dispatch_async(dispatch_get_main_queue(), ^{ [k->log addObject:@"main"]; });
  dispatch_async(dispatch_get_global_queue(0, 0), ^{ [k performSelectorOnMainThread:@selector(late:) withObject:@"hop" waitUntilDone:YES]; });
  NSDate *end = [NSDate dateWithTimeIntervalSinceNow:5];
  while ((k->count < 3 || k->log.count < 3) && [end timeIntervalSinceNow] > 0)
    [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  SAY("run loop", @"%d %@", k->count, [[k->log sortedArrayUsingSelector:@selector(compare:)] componentsJoinedByString:@" "]);
  __block NSUInteger got = 0;
  NSPipe *p = [NSPipe pipe];
  [[p fileHandleForWriting] writeData:[@"through a pipe" dataUsingEncoding:4]];
  [[p fileHandleForWriting] closeFile];
  SAY("pipe", @"%@", [[[NSString alloc] initWithData:[[p fileHandleForReading] readDataToEndOfFile] encoding:4] autorelease]);
  (void)got;
}

static NSString *hex(const void *p, size_t n) {
  NSMutableString *s = [NSMutableString string];
  for (size_t i = 0; i < n; i++)
    [s appendFormat:@"%02x", ((const unsigned char *)p)[i]];
  return s;
}

static void hashes(void) {
  unsigned char in[1000], o[1100], b[1100];
  for (int i = 0; i < 1000; i++)
    in[i] = i * 7 + i / 256;
  CC_MD5(in, 1000, o);
  SAY("md5", @"%@", hex(o, 16));
  CC_SHA1(in, 1000, o);
  SAY("sha1", @"%@", hex(o, 20));
  CC_SHA256(in, 1000, o);
  SAY("sha256", @"%@", hex(o, 32));
  CC_SHA512(in, 1000, o);
  SAY("sha512", @"%@", hex(o, 64));
  CCHmac(kCCHmacAlgSHA256, "key", 3, in, 100, o);
  SAY("hmac", @"%@", hex(o, 32));
  for (int k = 16; k <= 32; k += 8) {
    size_t n = 0, m = 0;
    int e = CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, in, k, in + 40, in, 999, o, sizeof o, &n);
    int d = CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, in, k, in + 40, o, n, b, sizeof b, &m);
    SAY("aes", @"%d %d %zu %zu %d %@", e, d, n, m, memcmp(b, in, 999), hex(o + n - 16, 16));
  }
  size_t n = 0;
  CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, in, 16, 0, in, 160, o, sizeof o, &n);
  SAY("ecb", @"%@", hex(o + 144, 16));
  CCCrypt(kCCEncrypt, kCCAlgorithm3DES, kCCOptionPKCS7Padding, in, 24, in, in, 100, o, sizeof o, &n);
  SAY("3des", @"%zu %@", n, hex(o, 16));
  CCKeyDerivationPBKDF(kCCPBKDF2, "password", 8, (const uint8_t *)"salt", 4, kCCPRFHmacAlgSHA1, 50, o, 20);
  SAY("pbkdf2", @"%@", hex(o, 20));
}

static int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static void libc(void) {
  double v[] = {0.1, 1.7, -2.3, 12.75, 300.5};
  for (int i = 0; i < 5; i++) {
    double x = v[i];
    SAY("maths", @"%.17g %.17g %.17g %.17g %.17g %.17g", sin(x), cos(x), tan(x), exp(x / 8), log(fabs(x)), pow(fabs(x), 0.37));
    SAY("maths", @"%.17g %.17g %.17g %.17g %.17g %.17g", atan(x), sinh(x / 40), cbrt(x), hypot(x, 3), fmod(x, 0.7), tgamma(fabs(x) / 9));
    SAY("floats", @"%.9g %.9g %.9g %.9g %.9g", sinf(x), cosf(x), expf(x / 8), logf(fabs(x)), powf(fabs(x), 1.5f));
    SAY("rounding", @"%g %g %g %g %ld %lld", floor(x), ceil(x), round(x), rint(x), lround(x), llrint(x));
  }
  int a[200];
  unsigned s = 7;
  for (int i = 0; i < 200; i++)
    a[i] = (s = s * 1103515245 + 12345) >> 8;
  qsort(a, 200, 4, cmp);
  int ok = 1;
  for (int i = 1; i < 200; i++)
    ok &= a[i - 1] <= a[i];
  SAY("sort", @"%d %d %d", ok, a[0], a[199]);
  char b[300];
  snprintf(b, sizeof b, "%a %.3Lf %+08.2e|%-6s|%*d|%lld|%#llx|%hhd|%5.1f%%", 0.15625, (long double)2.5, 12345.678, "ab", 7, 42, -(1ll << 40), 1ull << 45, 300, 99.44);
  SAY("printf", @"%s", b);
  char *e;
  SAY("strtod", @"%.17g %.17g %lld %llu", strtod("1.7976931348623157e308x", &e), strtod("0x1.8p-3", 0), strtoll("-9223372036854775808", 0, 10), strtoull("ffffffffffffffff", 0, 16));
  int d1 = 0, d2 = 0;
  char w1[20];
  sscanf("12 abc 0x1f", "%d %19s %i", &d1, w1, &d2);
  SAY("scanf", @"%d %s %d", d1, w1, d2);
  time_t t = 1500000000;
  struct tm m;
  gmtime_r(&t, &m);
  strftime(b, sizeof b, "%A %d %B %Y %H:%M:%S %j", &m);
  SAY("time", @"%s %ld", b, (long)timegm(&m));
  strcpy(b, "one,two;three");
  char *p = b, *c;
  while ((c = strsep(&p, ",;")))
    SAY("strsep", @"%s %zu", c, strcspn(c, "e"));
  SAY("divide", @"%lld %llu %lld", -(1ll << 50) / 12345, ~0ull / 987654321ull, -(1ll << 50) % 12345);
  jmp_buf j;
  volatile int hops = 0;
  if (setjmp(j) < 3)
    longjmp(j, ++hops);
  SAY("longjmp", @"%d", hops);
}

typedef void (*Fn)(void);
static struct {
  const char *n;
  Fn f;
} all[] = {{"strings", strings}, {"collections", collections}, {"numbers", numbers}, {"dates", dates}, {"data", data}, {"patterns", patterns}, {"runtime", runtime}, {"queues", queues}, {"files", files}, {"async", async}, {"threads", threads}, {"hashes", hashes}, {"libc", libc}};

NSUInteger run_fnd(char *o, NSUInteger i) {
  w = o;
  if (i >= sizeof all / sizeof *all)
    return 0;
  NSAutoreleasePool *p = [[NSAutoreleasePool alloc] init];
  out("==", all[i].n);
  all[i].f();
  [p drain];
  return w - o;
}
