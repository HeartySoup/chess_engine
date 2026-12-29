# Reads the rows of tools/dream_fit and finds what each fact about a wish is worth
# on average, in centipawns: one fit for each kind of piece, and the same for two
# halves of the positions, to see whether they agree.
#
#   python tools/dream_fit.py rows.tsv [more.tsv]
import sys
K="FOREVER HELD HITS_PAWNS HITS_PIECES AT_KING ROOM OPEN_FILE HALF_FILE SEVENTH BLOCKS GUARDS FREES CRAMPS ENTRY MIDDLE WAKES BEHIND_PASSED LEVER CHASES P_CRAMPS FIXES RANK P_FREES P_PASSED SUPPORTS AIR BARES MENDS T_ROOM T_OWN_BAD T_THEIR_BAD T_AT_YOU T_AT_THEM T_GUARD T_THEIR_POST T_OWN_POST T_THEIR_PAIR T_OWN_PAIR T_AHEAD T_BEHIND T_QUEENS T_BLOCKER T_COLOR".split()
rows=[]
for a in sys.argv[1:]:
    for l in open(a):
        f=l.split()
        if len(f)==7+len(K): rows.append([int(x) for x in f])
def solve(A,y):
    n=len(y); M=[A[i][:]+[y[i]] for i in range(n)]
    for i in range(n):
        p=max(range(i,n),key=lambda r:abs(M[r][i])); M[i],M[p]=M[p],M[i]
        for r in range(n):
            if r!=i and M[i][i]:
                k=M[r][i]/M[i][i]
                if k: M[r]=[a-k*b for a,b in zip(M[r],M[i])]
    return [M[i][n]/M[i][i] if M[i][i] else 0 for i in range(n)]
def fit(rs,cols,ridge=20):
    X=[[1.0]+[float(r[7+c]) for c in cols] for r in rs]; y=[max(-250,min(250,r[6])) for r in rs]
    n=len(cols)+1; A=[[sum(x[i]*x[j] for x in X)+(ridge if i==j and i else 0) for j in range(n)] for i in range(n)]
    return solve(A,[sum(x[i]*t for x,t in zip(X,y)) for i in range(n)])
def r2(rs,cols,w):
    y=[max(-250,min(250,r[6])) for r in rs]; p=[w[0]+sum(w[i+1]*r[7+c] for i,c in enumerate(cols)) for r in rs]; m=sum(y)/len(y)
    return 1-sum((a-b)**2 for a,b in zip(y,p))/sum((a-m)**2 for a in y)
G=[('PIECE',lambda r:r[1]==0,range(0,17)),('KN+BI',lambda r:r[1]==0 and r[2] in(1,2),range(0,17)),('ROOK',lambda r:r[1]==0 and r[2]==3,range(0,17)),('QUEEN',lambda r:r[1]==0 and r[2]==4,range(0,17)),('PAWN',lambda r:r[1]==1,range(17,28)),('TRADE',lambda r:r[1]==2,range(28,43)),('TRADE minor',lambda r:r[1]==2 and r[2] in(1,2),range(28,43))]
if __name__=='__main__':
    print(len(rows),len({r[0] for r in rows}))
    for name,sel,cols in G:
        rs=[r for r in rows if sel(r)]; a=[r for r in rs if r[0]%2]; b=[r for r in rs if r[0]%2==0]; cols=list(cols)
        if len(a)<50: continue
        w=fit(rs,cols); wa=fit(a,cols); wb=fit(b,cols)
        print(f"{name} n {len(rs)} mean {sum(r[6] for r in rs)/len(rs):.0f}  r2 on the other half {r2(b,cols,wa):.2f} {r2(a,cols,wb):.2f}  const {w[0]:.0f}")
        for i,c in enumerate(cols): print(f"   {K[c]:14} {w[i+1]:7.1f}  halves {wa[i+1]:7.1f} {wb[i+1]:7.1f}  seen {sum(r[7+c]!=0 for r in rs)}")
