#pragma once
#include <bits/stdc++.h>

using namespace std;

template<typename T>
vector<double> NormalizeDistribution(const vector<T> &dist)
{
    int32_t count = dist.size();
    vector<double> norm_dist(count+1, 0.0); //Include 0

    T total = T(0);
    for (const T &v : dist)
        total += v;
    
    for (int32_t i=0; i<count; i++)
        norm_dist[i+1] = (double)dist[i] / (double)total;

    return norm_dist;
}

vector<double> Convolve(const vector<double> &a, const vector<double> &v, int32_t limit_size=200)
{
    int32_t const na = a.size();
    int32_t const nv = v.size();
    int32_t const n  = min(na + nv - 1,limit_size);

    vector<double> conv_result(n, 0.0);

    for(int32_t i=0; i < n; ++i) {
        int32_t const jmn = (i >= nv - 1)? i - (nv - 1) : 0;
        int32_t const jmx = (i <  na - 1)? i            : na - 1;
        for(int32_t j=jmn; j <= jmx; ++j) {
            conv_result[i] += (a[j] * v[i - j]);
        }
    }

    return conv_result;
}

template<typename T>
void PrintDistributionInfo(const vector<T> &distribution, int total_w=1)
{
    int32_t total = distribution.size();

    cerr<<fixed<<setprecision(3);
        
    float average = 0;
    for (int32_t i=0; i<total; i++)
    {
        average += float(distribution[i]) * (i+1) / total_w;
    }

    cerr<<"[";
    for (int32_t i=0; i<total; i++)
    {
        cerr<<distribution[i];
        if (i<total-1)
            cerr<<", ";
    }
    cerr<<"], # " << average<<endl;
}

double SumFirstValues(const vector<double> &dist, int32_t amount)
{
    double res = 0.0;
    int32_t total = min(amount, (int32_t)dist.size());
    for (int32_t i=0; i<total; i++)
    {
        res += dist[i];
    }
    return res;
}

double GetProbability(vector<double> &dist, int total_max)
{
    vector<double> conv_result(1, 1.0);
    for (int32_t c=0; c<50; c++)
        conv_result = Convolve(conv_result, dist);
    
    double amount = SumFirstValues(conv_result, total_max);

    if (amount>0)
        return 1.0 / amount;
    else
        return DBL_MAX;
}
