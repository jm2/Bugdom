// TVOSStorage.m
// NSUserDefaults mirror of the user files kept in the purgeable tvOS Caches folder
// (see tvos_storage.h). Each file is stored as one NSData value keyed by its name.
// This file is part of Bugdom. https://github.com/jorio/bugdom

#import <Foundation/Foundation.h>
#include "tvos_storage.h"

static NSString* const kUserFileKeyPrefix = @"UserFile.";

static BOOL IsPlainFileName(NSString* name)
{
	return name.length > 0
		&& ![name hasPrefix:@"."]
		&& [name rangeOfString:@"/"].location == NSNotFound;
}

void TVOSStorage_RestoreFiles(const char* folderPath)
{
	if (!folderPath || !folderPath[0])
		return;

	@autoreleasepool
	{
		NSString* folder = [NSString stringWithUTF8String:folderPath];
		if (!folder)
			return;

		NSFileManager* fm = [NSFileManager defaultManager];
		[fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];

		NSDictionary<NSString*, id>* all = [[NSUserDefaults standardUserDefaults] dictionaryRepresentation];
		for (NSString* key in all)
		{
			if (![key hasPrefix:kUserFileKeyPrefix])
				continue;

			NSString* name = [key substringFromIndex:kUserFileKeyPrefix.length];
			id value = all[key];
			if (!IsPlainFileName(name) || ![value isKindOfClass:[NSData class]])
				continue;

			NSString* path = [folder stringByAppendingPathComponent:name];
			if ([fm fileExistsAtPath:path])
				continue;		// the cached copy survived; it is never older than the mirror

			if (![(NSData*) value writeToFile:path atomically:YES])
				NSLog(@"TVOSStorage: couldn't restore %@", name);
		}
	}
}

void TVOSStorage_BackupFile(const char* folderPath, const char* fileName)
{
	if (!folderPath || !folderPath[0] || !fileName)
		return;

	@autoreleasepool
	{
		NSString* folder = [NSString stringWithUTF8String:folderPath];
		NSString* name = [NSString stringWithUTF8String:fileName];
		if (!folder || !name || !IsPlainFileName(name))
			return;

		NSString* key = [kUserFileKeyPrefix stringByAppendingString:name];
		NSString* path = [folder stringByAppendingPathComponent:name];
		NSData* data = [NSData dataWithContentsOfFile:path];

		// NSUserDefaults persists on its own; -synchronize is deprecated and not needed.
		if (data)
			[[NSUserDefaults standardUserDefaults] setObject:data forKey:key];
		else if (![[NSFileManager defaultManager] fileExistsAtPath:path])
			[[NSUserDefaults standardUserDefaults] removeObjectForKey:key];
		// else: the file is there but couldn't be read; keep the last good copy.
	}
}
