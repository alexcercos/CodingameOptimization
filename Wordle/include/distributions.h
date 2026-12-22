#pragma once
#include <bits/stdc++.h>

using namespace std;

#include "nodes.h"


vector<int16_t> DistributionDiff(const vector<int16_t> &dist, const vector<int16_t> &dist_sub)
{
    vector<int16_t> result = dist;
    if (dist_sub.size() > result.size())
        result.resize(dist_sub.size(), 0);

    const size_t total = dist_sub.size();
    for (size_t i = 0; i < total; ++i)
        result[i] = int16_t(result[i] - dist_sub[i]);

    // Trim trailing zeros (check the last element)
    while (!result.empty() && result.back() == 0)
        result.pop_back();

    return result;
}

void InsertToDist(vector<int16_t> &dist, int position, int16_t value)
{
    while (dist.size()<=position)
        dist.push_back(0);
    dist[position] += value;
}

void DistributionForward(WordNode &node, WordNode (&nodes)[])
{
    node.forward_dist.clear();
    for (const auto& [key, c] : node.cls)
    {
        if (c.node_index<0) continue;
        DistributionForward(nodes[c.node_index], nodes);   
    }

    //Merge

    for (const auto& [key, c] : node.cls)
    {
        if (key == CORRECT_POS)
        {
            assert(c.amount==1);
            InsertToDist(node.forward_dist, 0, c.amount);
        }
        else if (c.amount<=1)
        {
            InsertToDist(node.forward_dist, 1, c.amount);
        }
        else
        {
            int32_t n_i = c.node_index;
            assert(n_i>0);
            for (int i=0; i<nodes[n_i].forward_dist.size(); i++)
            {
                InsertToDist(node.forward_dist, i+1, nodes[n_i].forward_dist[i]);
            }
        }
    }

    while (!node.forward_dist.empty() && node.forward_dist.back() == 0)
        node.forward_dist.pop_back();
}

void DistributionBackward(WordNode &node, WordNode (&nodes)[], vector<int16_t> &diff_dist)
{
    int parent = node.parent;
    int reflevel = 1;

    while (parent>0)
    {
        for (int i=0; i<diff_dist.size(); i++)
            InsertToDist(nodes[parent].forward_dist, reflevel+i, diff_dist[i]);
        
        while (!nodes[parent].forward_dist.empty() && nodes[parent].forward_dist.back() == 0)
            nodes[parent].forward_dist.pop_back();
        assert(node.level-nodes[parent].level == reflevel);
        parent = nodes[parent].parent;
        reflevel++;
    }

    // Root

    assert(reflevel == node.level);
    for (int i=0; i<diff_dist.size(); i++)
        InsertToDist(nodes[parent].forward_dist, reflevel+i, diff_dist[i]);
    
    while (!nodes[parent].forward_dist.empty() && nodes[parent].forward_dist.back() == 0)
        nodes[parent].forward_dist.pop_back();
}
