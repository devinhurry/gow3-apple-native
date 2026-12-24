// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>

/* Reads the package label only. Launch still checks the full image and pins. */
NSString *G3ShaderFingerprint(NSURL *graphics);

/* Returns the selected ROM format, optional artwork and paired Metal libraries.
 * The app never expands a game volume into its writable container. */
NSDictionary *G3ReadVolumes(NSURL *game, NSURL *graphics, NSDictionary *pins, NSString **problem);
