// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>

// Only validated, deduplicated tasks enter this ranking. Estimate demand
// from the number of distinct past descriptors sharing a stage. A pair
// seen on this device outranks a new pairing in the packaged seed.
// Sort indices so descriptors (including live library references) are
// neither decoded again nor modified. Preserve discovery order on ties.
static NSUInteger g3RankWarmTasks(NSMutableArray<NSArray *> *tasks, NSSet *history) {
    NSCountedSet *vertex=[NSCountedSet set], *fragment=[NSCountedSet set];
    for (NSArray *task in tasks) {
        NSArray *row=task[0];
        if (row.count==2 && [history containsObject:row]) {
            [vertex addObject:row[1][0]];
            [fragment addObject:row[1][1]];
        }
    }
    NSMutableArray *rank=[NSMutableArray arrayWithCapacity:tasks.count];
    NSMutableArray *order=[NSMutableArray arrayWithCapacity:tasks.count];
    for (NSArray *task in tasks) {
        NSArray *row=task[0];
        NSUInteger score=[history containsObject:row] ? 2*tasks.count+1 : 0;
        if (row.count==2) {
            score+=[vertex countForObject:row[1][0]]+[fragment countForObject:row[1][1]];
        }
        [rank addObject:@(score)];
        [order addObject:@(order.count)];
    }
    [order sortWithOptions:NSSortStable usingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) {
        return [rank[b.unsignedIntegerValue] compare:rank[a.unsignedIntegerValue]];
    }];
    NSArray *original=[tasks copy];
    NSUInteger moved=0;
    for (NSUInteger i=0;i<tasks.count;i++) {
        NSUInteger from=[order[i] unsignedIntegerValue];
        if (i!=from) { tasks[i]=original[from]; ++moved; }
    }
    return moved;
}
