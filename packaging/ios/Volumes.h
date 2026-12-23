// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>

/* Returns a bounded set of verified resources for the Metal and CPU checks.
 * The app never expands a game volume into its writable container. */
NSDictionary *G3ReadVolumes(NSURL *game, NSURL *graphics, NSDictionary *pins, NSString **problem);
