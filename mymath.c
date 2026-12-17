#include <sl_def.h>
#include "def.h"

#include "mymath.h"

#define MATH_TOLERANCE (16384)
#define RAND_TBL_SIZE	(64)

	static int realNormal[XYZ] = {0, 0, 0};
	static FIXED pFNn[XYZ] = {0, 0, 0};
	
	volatile int * DVSR = ( int*)0xFFFFFF00;
	volatile int * DVDNTA = ( int*)0xFFFFFF04; //(for 32/32 operations)
	volatile int * DVDNTH = ( int*)0xFFFFFF10; //(for 64/32 operations, high 32)
	volatile int * DVDNTL = ( int*)0xFFFFFF14; //(for 64/32 operations, low 32)
	volatile int * SHADOW = ( int*)0xFFFFFF1C; //(Read-only DVDNTL / DVDNTA)
	
	static short randIter;
	static short randRollover;
	static int randTbl[RAND_TBL_SIZE] = {
	-3948 * 16, -476 * 16, -3297 * 16, -3255 * 16, -2217 * 16, -290 * 16, 10 * 16, -3198 * 16, 3730 * 16, -2235 * 16, -2106 * 16, -3604 * 16, 1372 * 16, 2450 * 16,
	984 * 16, -2254 * 16, -990 * 16, -1360 * 16, -1841 * 16, 2003 * 16, -513 * 16, 801 * 16, -3412 * 16, -3463 * 16, -2715 * 16, -2985 * 16, 3003 * 16, -3055 * 16,
	-1005 * 16, -3517 * 16, 1375 * 16, -1066 * 16, -1551 * 16, 8 * 16, -32 * 16, -787 * 16, -131 * 16, 686 * 16, 148 * 16, -2938 * 16, -215 * 16, 978 * 16, -2598 * 16,
	939 * 16, -662 * 16, -3899 * 16, -2104 * 16, 3830 * 16, -260 * 16, 2401 * 16, -4075 * 16, 1066 * 16, -1932 * 16, 3211 * 16,
	-3116 * 16, 2520 * 16, -1138 * 16, -2549 * 16, -3340 * 16, -1012 * 16, -1816 * 16, 3993 * 16, 1358 * 16, -3556 * 16
	};

//Returns a random value between fixed point +1 and fixed point -1
inline int 		getRandom(void)
{
	randIter = (randIter >= RAND_TBL_SIZE) ? 0 : randIter+1;
	return randTbl[randIter];
}

//Maintenance function for getRandom
//I just tried a bunch of shit and this turned out to be what works
//The goal is to keep rollovers of the random table to be unique on a per-frame basis
//This fails, but it fails less than 50% of the time, so it looks convincing.
inline void		maintRand(void)
{
	if(randRollover > randIter)
	{
		randIter = randRollover & (RAND_TBL_SIZE-1);
		randRollover = randIter;
	}
	randRollover += 1;
}

//this particular arrangement of C coaxes GCC into outputting dmuls.l followed by sts mach, sts macl, and xtrct
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wlong-long"
inline int        fxm(int d1, int d2) //Fixed Point Multiplication
{
    unsigned long long c =  (unsigned long long)d1 * (unsigned long long)d2;
    return c>>16;
}
#pragma GCC diagnostic pop


inline FIXED	fxdot(FIXED * ptA, FIXED * ptB) //Fixed-point dot product
{
	register volatile FIXED rtval;
	asm(
		"clrmac;"
		"mac.l @%[ptr1]+,@%[ptr2]+;"
		"mac.l @%[ptr1]+,@%[ptr2]+;"
		"mac.l @%[ptr1]+,@%[ptr2]+;"
		"sts MACH,r1;"
		"sts MACL,%[ox];"
		"xtrct r1,%[ox];"
		: 	[ox] "=r" (rtval), [ptr1] "+p" (ptA) , [ptr2] "+p" (ptB)	//OUT
		:																//IN
		:	"r1", "mach", "macl"										//CLOBBERS
	);
	return rtval;
}

inline FIXED	fxdiv(FIXED dividend, FIXED divisor) //Fixed-point division
{

	*DVSR = divisor;
	*DVDNTH = (dividend>>16);
	*DVDNTL = (dividend<<16);
	return (*DVDNTL);
	// register volatile int quotient;
	// asm(
	// "mov.l %[dvs], @%[dvsr];"
	// "mov %[dvd], r1;" //Move the dividend to a general-purpose register, to prevent weird misreading of data.
	// "shlr16 r1;"
	// "exts.w r1, r1;" //Sign extension in case value is negative
	// "mov.l r1, @%[nth];" //Expresses "*DVDNTH = dividend>>16"
	// "mov %[dvd], r1;"
	// "shll16 r1;"
	// "mov.l r1, @%[ntl];" //Expresses *DVDNTL = dividend<<16";
	// "mov.l @%[ntl], %[out];" //Get result.
		// : 	[out] "=r" (quotient)											//OUT
		// :	[dvs] "r" (divisor), [dvd] "r" (dividend), [dvsr] "r" (DVSR), [nth] "r" (DVDNTH), [ntl] "r" (DVDNTL)		//IN
		// :	"r1"															//CLOBBERS
	// );
	// return quotient;
}

//Set data in s for division unit.
 //Defined as "dividend / divisor", for fixed points, using division unit
inline void		SetFixDiv(FIXED dividend, FIXED divisor)
{

/*
SH7604 Manual Information:

The 64-bit dividend is set in dividend s H and L (DVDNTH and DVDNTL).
First set the value in DVDNTH. When a value is written to DVDNTL, the 64-bit ÷ 32-bit operation begins.
After the operation, the 32-bit remainder is written to DVDNTH and the 32-bit quotient is written to DVDNTL.

[ME:]These s can only be accessed via pointers. . . because our compiler is not aware of them.
*/	

*DVSR = divisor;
*DVDNTH = (dividend>>16);
*DVDNTL = (dividend<<16);
	
}

//Set data in s for division unit.
 //Defined as "dividend / divisor", for fixed points, using division unit
inline void		SetDiv(int dividend, int divisor)
{

/*
SH7604 Manual Information:

First set the value in DVSR. When a value is written to DVDNTA, the 32-bit ÷ 32-bit operation begins.
After the operation, the 32-bit remainder is written to DVDNTH and the 32-bit quotient is written to DVDNTA.
To retrieve the result, get the data from the SHADOW pointer (data = *SHADOW;)

[ME:]These s can only be accessed via pointers. . . because our compiler is not aware of them.
*/	

*DVSR = divisor;
*DVDNTA = dividend;
	
}

inline void	swap_ushort(unsigned short * a, unsigned short * b)
{
	unsigned short e = *a;
	*a = *b;
	*b = e;
}

//I rarely ever use slSquartFX, sooo... fxSquart
//stolen from SRL / danny
int		fxSquart(int input)
{
    int remainder = input;
    int root = 0;
    int bit = 0x40000000;

    while (bit > 0x40)
    {
        int trial = root + bit;
        if (remainder >= trial)
        {
            remainder -= trial;
            root = trial + bit;
        }
        remainder <<= 1;
        bit >>= 1;
    }

    return root >>=8;
}

//also stolen from SRL
int		squart(int input)
{
    int baseEstimation = 1;
    int estimation = input >> 2;

    while (baseEstimation < estimation)
    {
        estimation >>= 1;
        baseEstimation <<= 1;
    }

    return baseEstimation + estimation;
}

int		crazy_length(int * input)
{
	int min = JO_ABS(input[X]);
	int mid = JO_ABS(input[Y]);
	int max = JO_ABS(input[Z]);
	int swap;
	//At the end of this statement, we know that "mid" is not the minimum.
	if(min > mid)
	{
	min = JO_ABS(input[Y]);
	mid = JO_ABS(input[X]);
	}
	
	//At the end of this statement, we know that "max" is greater than "mid".
	if(mid > max)
	{
		swap = max;
		max = mid;
		mid = swap;
	}
	//At the end of this statement, we know that "mid" is greater than "min". 
	if(min > mid)
	{
		swap = min;
		min = mid;
		mid = swap;
	}
	// Alpha is close to 1, beta is ~0.4, gamma is ~0.25
	// These coefficients give good accuracy and can be calculated with shifts/adds
	//int alpha = max;
	
	// beta = 0.375 = 3/8 = 1/2 - 1/8
	//int beta = (mid >> 1) - (mid >> 3);
	
	// gamma = 0.25 = 1/4
	//int gamma = min >> 2;
	
	return max + ((mid>>1)-(mid>>3)) + (min>>2);
}
 
//////////////////////////////////
// Shorthand to turn two points (to represent a segment) into a vector
//////////////////////////////////
inline void	segment_to_vector(FIXED * start, FIXED * end, FIXED * out)
{
	out[X] = (start[X] - end[X]);
	out[Y] = (start[Y] - end[Y]);
	out[Z] = (start[Z] - end[Z]);
}

//////////////////////////////////
// un-fixed point the vectors and get a length out of it
//////////////////////////////////
int unfix_length(FIXED Max[XYZ], FIXED Min[XYZ])
{
	static int vdif[XYZ];
	segment_to_vector(Max, Min, vdif);
	vdif[X]>>=16;
	vdif[Y]>>=16;
	vdif[Z]>>=16;
	return squart( (vdif[X] * vdif[X]) + (vdif[Y] * vdif[Y]) + (vdif[Z] * vdif[Z]) );
}

//////////////////////////////////
// Manhattan
//
// Cube root scalar.
// 1.25992104989ish / 3 = 0.2467ish * 65536 = 16168
//
//////////////////////////////////
FIXED		approximate_distance(FIXED * p0, FIXED * p1)
{
	// POINT difference;
	// segment_to_vector(p0, p1, difference);
	// int max = JO_MAX(JO_ABS(difference[X]), JO_MAX(JO_ABS(difference[Y]), JO_ABS(difference[Z])));
	// if(max == JO_ABS(difference[X]))
	// {
		// return JO_ABS(p0[X] - p1[X]) + fxm(JO_ABS(p0[Y] - p1[Y]), 16168) + fxm(JO_ABS(p0[Z] - p1[Z]), 16168);
	// } else if(max == JO_ABS(difference[Y]))
	// {
		// return JO_ABS(p0[Y] - p1[Y]) + fxm(JO_ABS(p0[X] - p1[X]), 16168) + fxm(JO_ABS(p0[Z] - p1[Z]), 16168);
	// } else {
		// return JO_ABS(p0[Z] - p1[Z]) + fxm(JO_ABS(p0[Y] - p1[Y]), 16168) + fxm(JO_ABS(p0[X] - p1[X]), 16168);
	// }
	return (JO_ABS(p0[X] - p1[X]) + JO_ABS(p0[Y] - p1[Y]) + JO_ABS(p0[Z] - p1[Z]));
}

//////////////////////////////////
// "fast inverse square root", but fixed-point
// Newton-Raphsom root-seeking sequence
//////////////////////////////////
FIXED		fxisqrt(int input)
{

	//let's do this -- let's modify this to work kind of like the assembly variant.
	
	if(input <= 65536){
		return 65536;
	}
	
	
	int pushrsamp = input>>16;
	int msb = 0;
	
	while(pushrsamp)
	{
		pushrsamp >>=1;
		msb++;
	}

	int yIsqr = 1<<8;
	int shoffset = (8 - ((msb)>>1));
	yIsqr<<=shoffset;
	//y = (y * (98304 - ( ( (x>>1) * ((y * y)>>16 ) )>>16 ) ) )>>16;   x2
	return (fxm(yIsqr, (98304 - fxm((input>>1), (yIsqr * yIsqr)>>16))));

}


int			isqrtASM(int * ptA, int * ptB)
{
	//Let's write this in assembly, but start it at the MAC part.
	register volatile int rtval;
	asm(
		"clrmac;"
		"mac.l @%[ptr1]+,@%[ptr2]+;"
		"mac.l @%[ptr1]+,@%[ptr2]+;"
		"mac.l @%[ptr1]+,@%[ptr2]+;"
		"sts MACH,r1;"
		"sts MACL,r2;"
		"xtrct r1,r2;" //result of fxdot in R2 --xSR in R2
		"mov r2,r1;" //the code was made for Q16.16 - if we use R1 directly, we're dealing with more bits than expected.
		"shlr16 r1;"
		"mov #1,r4;" //move literal 1 to r4
		"cmp/hi r4,r1;" // compare high 32 bits with zero. if greater than zero, T=1
		"bf GIVEONE;" //if T=0 (value not greater than zero), jump to end of shift sequence
		"shlr r1;" //Shift sample right one
		"mov #1,r5;" //Move a literal #1 to r5
		"cmp/hi r4,r1;"
		"bf ENDSHIFT;"
		"ROTL:" //Shift sequence loop
		"shlr r1;" //Shift sample right once
		"add #1,r5;" //Add 1 to MSB counter
		"cmp/hi r4,r1;" //is sample >0?
		"bf ENDSHIFT;" //if not greater than 0, jump
		"bra ROTL;"
		"ENDSHIFT:"
		"mov #8,r6;" //Next to calculate the shift offset is 16 - (msb>>1). We are assuming the shift count is never more than 16, which we divide in half for 8, therefore its never more than 8.
		"shlr r5;"
		"sub r5,r6;" //r6 - r5 aka 8 - (msb>>1) - r6 contains the initial guess shift count
		"shll8 r4;" //1<<8
		"cmp/pl r6;" //We need to check if r6 is positive or if it is zero.
		"bf SHIFTOUT;" //In that case shift is negative or zero, jump to end of shift sequence.
		"SHIFTLOW:"
		"shll r4;" //yIsqr being shifted in r4
		"dt r6;" //R6-1. If 6 is non-zero, jump to shift more.
		"bf SHIFTLOW;"
		"SHIFTOUT:"
		"nop;" //Special note. Since the shift count is 16 - msb, yIsqr is known to be less than 16 bits long. Therefore, we can use cheaper mul.
		"mul.l r4,r4;"
		"sts MACL,r5;" //working result in R5
		"shlr16 r5;"
		"shar r2;"
		"dmuls.l r2,r5;"
		"sts MACH,r5;"
		"sts MACL,r1;"
		"xtrct r5,r1;" //result of fixed point mul in r1
		"mov #96,r6;" //Hint: SH2 8-bit mov immediate is signed.
		"shll2 r6;"
		"shll8 r6;" //98304 in r6
		"sub r1,r6;" //r6 - r1 -> r6 (98304)
		"dmuls.l r6,r4;"
		"sts MACH,r1;"
		"sts MACL,%[ox];"
		"xtrct r1,%[ox];" //result of fixed point mul in %[ox] -- end of calculation
		"bra ENDOUT;"
		"GIVEONE:"
		"shll16 r4;"
		"mov r4,%[ox];"
		"ENDOUT:"
		: 	[ox] "=r" (rtval), [ptr1] "+p" (ptA) , [ptr2] "+p" (ptB)	//OUT
		:																//IN
		:	"r1", "r2", "r4", "r5", "r6", "mach", "macl"										//CLOBBERS
	);
	return rtval;
}
//////////////////////////////////
// "fast inverse square root x2", but fixed-point
//////////////////////////////////
FIXED		fxisqrt_iterations(FIXED input, int iterations)
{
	
	FIXED xSR = 0;
	FIXED pushrsamp = 0;
	FIXED msb = 0;
	FIXED shoffset = 0;
	FIXED yIsqr = 0;
	
	if(input <= 65536){
		return 65536;
	}
	
	xSR = input>>1;
	pushrsamp = input;
	
	while(pushrsamp & 0xFFFF0000)
	{
		pushrsamp >>=1;
		msb++;
	}

	shoffset = (16 - ((msb)>>1));
	yIsqr = 1<<shoffset;
	//y = (y * (98304 - ( ( (x>>1) * ((y * y)>>16 ) )>>16 ) ) )>>16;   x2
	for(int i = 0; i < iterations; i++)
	{
	yIsqr = (fxm(yIsqr, (98304 - fxm(xSR, fxm(yIsqr, yIsqr)))));
	}
	return yIsqr;
}

void	fxrotX(int * v_in, int * v_out, int angle)
{
	int cosinus = slCos(angle);
	int sinus = slSin(angle);
	
	/*
	Mtx:
	xx xy xz
	yx yy yz
	zx zy zz
	
	Forward X:
	1		1		1
	1		cos*yy	-sin*yz
	1		sin*zy	cos*zz
	
	Transpose X?:
	1		1		1
	1		cos*yy	sin*zy
	1		-sin*yz	cos*zz
	*/
	
	//Vector X unchanged
	v_out[X] = v_in[X];
	v_out[Y] = fxm(cosinus, v_in[Y]) - fxm(sinus, v_in[Z]);
	v_out[Z] = fxm(sinus, v_in[Y]) + fxm(cosinus, v_in[Z]);
}

void	fxrotY(int * v_in, int * v_out, int angle)
{
	int cosinus = slCos(angle);
	int sinus = slSin(angle);
	
	/*
	Mtx:
	xx xy xz
	yx yy yz
	zx zy zz
	
	Forward Y:
	cos*xx	1		sin*xz
	1		1		1
	-sin*zx	1		cos*zz
	
	Transpose Y?:
	cos*xx	1		-sin*zx
	1		1		1
	sin*xz	1		cos*zz
	*/
	
	v_out[X] = fxm(cosinus, v_in[X]) + fxm(sinus, v_in[Z]);
	//Vector Y unchanged
	v_out[Y] = v_in[Y];
	v_out[Z] = fxm(sinus, -v_in[X]) + fxm(cosinus, v_in[Z]);
}

void	fxrotZ(int * v_in, int * v_out, int angle)
{
	int cosinus = slCos(angle);
	int sinus = slSin(angle);
	
	/*
	Mtx:
	xx xy xz
	yx yy yz
	zx zy zz
	
	Forward Z:
	cos*xx	-sin*xy	1
	sin*yx	cos*yy	1
	1		1		1
	
	Transpose Z?:
	cos*xx	sin*yx	1
	-sin*xy	cos*yy	1
	1		1		1
	*/
	
	v_out[X] = fxm(cosinus, v_in[X]) - fxm(sinus, v_in[Y]);
	v_out[Y] = fxm(sinus, v_in[X]) + fxm(cosinus, v_in[Y]);
	v_out[Z] = v_in[Z];
	//Vector Z unchanged
}

/**
INPUTS:
This function is equivalent to slRotAX.
Matrix: the matrix space the axis is relative to
Axis: the axis to pivot about (yaw)
Angle: The angle to rotate about the axis
Special note: AXIS is commuted through the matrix.
For example, (0, 1, 0) will be the matrix' Y axis, (1, 0 ,0) will be the matrix' X axis, (0, 0, 1) will be the matrix' Z axis.
**/
void	fxRotLocalAxis(int * mtx, int * axis, int angle)
{
	int ix[3] = {1<<16, 0, 0};
	int iy[3] = {0, 1<<16, 0};
	int iz[3] = {0, 0, 1<<16};
	
	int cosinus = slCos(angle);
	int sinus = slSin(angle);
		
	ix[X] = fxm(fxm(axis[X], axis[X]), ((1<<16) - cosinus)) + cosinus;
	ix[Y] = fxm(fxm(axis[X], axis[Y]), ((1<<16) - cosinus)) - fxm(axis[Z], sinus); // SGL - Google deviation (+)
	ix[Z] = fxm(fxm(axis[X], axis[Z]), ((1<<16) - cosinus)) + fxm(axis[Y], sinus); // SGL - Google deviation (-)
	
	iy[X] = fxm(fxm(axis[Y], axis[X]), ((1<<16) - cosinus)) + fxm(axis[Z], sinus);
	iy[Y] = fxm(fxm(axis[Y], axis[Y]), ((1<<16) - cosinus)) + cosinus;
	iy[Z] = fxm(fxm(axis[Y], axis[Z]), ((1<<16) - cosinus)) - fxm(axis[X], sinus);
	
	iz[X] = fxm(fxm(axis[Z], axis[X]), ((1<<16) - cosinus)) - fxm(axis[Y], sinus);
	iz[Y] = fxm(fxm(axis[Z], axis[Y]), ((1<<16) - cosinus)) + fxm(axis[X], sinus);
	iz[Z] = fxm(fxm(axis[Z], axis[Z]), ((1<<16) - cosinus)) + cosinus;
	
	int trapX[3] = {mtx[0], mtx[3], mtx[6]};
	int trapY[3] = {mtx[1], mtx[4], mtx[7]};
	int trapZ[3] = {mtx[2], mtx[5], mtx[8]};
	
	mtx[0] = fxdot(ix, trapX);
	mtx[1] = fxdot(ix, trapY);
	mtx[2] = fxdot(ix, trapZ);
	mtx[3] = fxdot(iy, trapX);
	mtx[4] = fxdot(iy, trapY);
	mtx[5] = fxdot(iy, trapZ);
	mtx[6] = fxdot(iz, trapX);
	mtx[7] = fxdot(iz, trapY);
	mtx[8] = fxdot(iz, trapZ);
	
}

void	fxMatrixMul(int * matrix_1, int * matrix_2, int * output_matrix)
{
	int * ix1 = matrix_1;
	int * iy1 = &matrix_1[3];
	int * iz1 = &matrix_1[6];
	int * ip1 = &matrix_1[9]; //(Position)
	
	int * ix2 = matrix_2;
	int * iy2 = &matrix_2[3];
	int * iz2 = &matrix_2[6];
	int * ip2 = &matrix_2[9]; //(Position)
	//Row -> Column Transpose
	int trap1X[3] = {ix1[X], iy1[X], iz1[X]};
	int trap1Y[3] = {ix1[Y], iy1[Y], iz1[Y]};
	int trap1Z[3] = {ix1[Z], iy1[Z], iz1[Z]};
	
	output_matrix[9]  = fxdot(trap1X, ip2) + ip1[X];
	output_matrix[10] = fxdot(trap1Y, ip2) + ip1[Y];
	output_matrix[11] = fxdot(trap1Z, ip2) + ip1[Z];
	
	output_matrix[0] = fxdot(trap1X, ix2);
	output_matrix[1] = fxdot(trap1X, iy2);
	output_matrix[2] = fxdot(trap1X, iz2);
	
	output_matrix[3] = fxdot(trap1Y, ix2);
	output_matrix[4] = fxdot(trap1Y, iy2);
	output_matrix[5] = fxdot(trap1Y, iz2);
	
	output_matrix[6] = fxdot(trap1Z, ix2);
	output_matrix[7] = fxdot(trap1Z, iy2);
	output_matrix[8] = fxdot(trap1Z, iz2);

}

void	fxMatrixApplyTranslation(int * matrix)
{
	//////////////////////////////////
	// Commutes a translation through a rotation matrix to a position on the fourth column via transpose multiplication
	//////////////////////////////////
	int * ix1 = &matrix[0];
	int * iy1 = &matrix[3];
	int * iz1 = &matrix[6];
	int * ip1 = &matrix[9]; //(Position)
	//Row -> Column Transpose
	int trap1X[3] = {ix1[X], iy1[X], iz1[X]};
	int trap1Y[3] = {ix1[Y], iy1[Y], iz1[Y]};
	int trap1Z[3] = {ix1[Z], iy1[Z], iz1[Z]};
	int trap1P[3] = {ip1[X], ip1[Y], ip1[Z]};
	ip1[X] = fxdot(trap1X, trap1P);
	ip1[Y] = fxdot(trap1Y, trap1P);
	ip1[Z] = fxdot(trap1Z, trap1P);
	
}

void	zero_matrix(int * mtx)
{
	for(int i = 0; i < 12; i++)
	{
		mtx[i] = 0;
	}
}

void	copy_matrix(int * mtx_dst, int * mtx_src)
{
	for(int i = 0; i < 12; i++)
	{
		mtx_dst[i] = mtx_src[i];
	}
}

void	cpy3(FIXED * dst, FIXED * src)
{
	dst[X] = src[X];
	dst[Y] = src[Y];
	dst[Z] = src[Z];
}

//note: vector_in cannot have negative components
void	quick_normalize(FIXED * vector_in, FIXED * vector_out)
{
	//Shift inputs rsamp by 8, to prevent overflow.
	static FIXED vmag = 0;
	//Tested: The "crazy length" function by Danny from SRL is indeed the fastest/best solution.
	vmag = fxdiv(65536,crazy_length(vector_in));
	//vmag = zTable[(crazy_length(vector_in)>>16)];
	vector_out[X] = fxm(vmag, vector_in[X]);
	vector_out[Y] = fxm(vmag, vector_in[Y]);
	vector_out[Z] = fxm(vmag, vector_in[Z]);
}


void	accurate_normalize(FIXED * vector_in, FIXED * vector_out)
{
	//Shift inputs rsamp by 8, to prevent overflow.
	static FIXED vmag = 0;
	vmag = fxdiv(65536,crazy_length(vector_in));
	vector_out[X] = fxm(vmag, vector_in[X]);
	vector_out[Y] = fxm(vmag, vector_in[Y]);
	vector_out[Z] = fxm(vmag, vector_in[Z]);
}

int		normalize_with_scale(FIXED * vector_in, FIXED * vector_out)
{
	//Shift inputs rsamp by 8, to prevent overflow.
	static FIXED vmag = 0;
	vmag = fxSquart(fxm(vector_in[X],vector_in[X]) + fxm(vector_in[Y],vector_in[Y]) + fxm(vector_in[Z],vector_in[Z]));
	int scale = vmag;
	vmag = fxdiv(1<<16, vmag);
	vector_out[X] = fxm(vmag, vector_in[X]);
	vector_out[Y] = fxm(vmag, vector_in[Y]);
	vector_out[Z] = fxm(vmag, vector_in[Z]);
	return scale;
}

void	fxcross(FIXED * vector1, FIXED * vector2, FIXED * output)
{
	output[X] = fxm(vector1[Y], vector2[Z]) - fxm(vector1[Z], vector2[Y]);
	output[Y] = fxm(vector1[Z], vector2[X]) - fxm(vector1[X], vector2[Z]);
	output[Z] = fxm(vector1[X], vector2[Y]) - fxm(vector1[Y], vector2[X]);
}


//////////////////////////////////
// Checks if "point" is between "start" and "end".
//////////////////////////////////
Bool	isPointonSegment(FIXED * point, FIXED * start, FIXED * end, int tolerance)
{
	FIXED max[XYZ];
	FIXED min[XYZ];
	
	max[X] = JO_MAX(start[X], end[X]);
	max[Y] = JO_MAX(start[Y], end[Y]);
	max[Z] = JO_MAX(start[Z], end[Z]);

	min[X] = JO_MIN(start[X], end[X]);
	min[Y] = JO_MIN(start[Y], end[Y]);
	min[Z] = JO_MIN(start[Z], end[Z]);
	
	if(point[X] >= (min[X] - tolerance) && point[X] <= (max[X] + tolerance) &&
		point[Y] >= (min[Y] - tolerance) && point[Y] <= (max[Y] + tolerance) &&
		point[Z] >= (min[Z] - tolerance) && point[Z] <= (max[Z] + tolerance)){
				return true;
	} else {
		return false;
	}
}

	//output[X] = fxm(vector1[Y], vector2[Z]) - fxm(vector1[Z], vector2[Y]);
	//output[Y] = fxm(vector1[Z], vector2[X]) - fxm(vector1[X], vector2[Z]);
	//output[Z] = fxm(vector1[X], vector2[Y]) - fxm(vector1[Y], vector2[X]);

//////////////////////////////////
//
//	Provides the intersection or nearest-coincident point of two lines.
//	These two lines have parameters of a point (pt_a / pt_b) and a vector (v_a / v_b).
//	Inputs vA and vB are *not* unit vectors. At least one of them can be, but both **CANNOT** be unit vectors.
//	The parameter "intersection" is the output.
//	Another good hint is, this function returns the scale from point A to the intersection point.
//	If you made vA out of a segment and ptA is one of the points on the segment you used,
//	if the scale is less than one, the intersection point is on the segment.
//
//////////////////////////////////
int	line_intersection_function(FIXED * ptA, FIXED * vA, FIXED * ptB, FIXED * vB, FIXED * intersection)
{
	/*
	scale_to_point = dot(cross(dc,db),cross(da,db)) / dot(cross(da,db),cross(da,db));
	da = vector for line A
	db = vector for line B
	dc = difference of A and B (new vector)
	We subtract, because I don't know that's just what put it in the right spot,
	fuck you, do not pass go, do not collect 200 rubles
	*/
	
	VECTOR vC = {ptA[X] - ptB[X], ptA[Y] - ptB[Y], ptA[Z] - ptB[Z]};
	VECTOR crossCB;
	VECTOR crossAB;
	fxcross(vC, vB, crossCB);
	fxcross(vA, vB, crossAB);
	int sclA = fxdiv(fxdot(crossCB, crossAB), fxdot(crossAB, crossAB));
	
	intersection[X] = ptA[X] - fxm(sclA, vA[X]);
	intersection[Y] = ptA[Y] - fxm(sclA, vA[Y]);
	intersection[Z] = ptA[Z] - fxm(sclA, vA[Z]);
	return sclA;
}

//Tests if two line segments (ptA1->ptA2 and ptB1->ptB2) are parallel.
//Then runs a simple test to see if one is on one another's segment.
int segment_line_fitting_function(int * ptA1, int * ptA2, int * ptB1, int * ptB2)
{
	
	int vnA12[3] = {ptA2[X] - ptA1[X], ptA2[Y] - ptA1[Y], ptA2[Z] - ptA1[Z]};
	int vnB12[3] = {ptB2[X] - ptB1[X], ptB2[Y] - ptB1[Y], ptB2[Z] - ptB1[Z]};
	
	int crossAB[3] = {0,0,0};
	
	fxcross(vnA12, vnB12, crossAB);
	
	if(JO_ABS((crossAB[X] + crossAB[Y] + crossAB[Z])) < 1024)
	{
		//Why test every one?
		//We don't know which segment envelopes the other; one might be waaay larger and we don't know if it is A or B.
		if(isPointonSegment(ptB1, ptA1, ptA2, 0))
		{
			if(isPointonSegment(ptB2, ptA1, ptA2, 0))
			{
				return 1;
			}
		}
		if(isPointonSegment(ptA1, ptB1, ptB2, 0))
		{
			if(isPointonSegment(ptA2, ptB1, ptB2, 0))
			{
				return 1;
			}
		}

	}
	return 0;
}

void	print_from_id(Uint8 normid, Uint8 spotX, Uint8 spotY)
{
	if(normid == N_Xp){
		slPrint("((X)", slLocate(spotX, spotY));
	}
	if(normid == N_Xn){
		slPrint("(NX)", slLocate(spotX, spotY));
	}
	if(normid == N_Yp){
		slPrint("((Y)", slLocate(spotX, spotY));
	}
	if(normid == N_Yn){
		slPrint("(NY)", slLocate(spotX, spotY));
	}
	if(normid == N_Zp){
		slPrint("((Z)", slLocate(spotX, spotY));
	}
	if(normid == N_Zn){
		slPrint("(NZ)", slLocate(spotX, spotY));
	}
}

//////////////////////////////////
//A helper function which checks the X and Z signs of a vector to find its domain.
//////////////////////////////////
Uint8	solve_domain(int x_axis, int y_axis)
{
	if(x_axis > 0 && y_axis > 0){
		return 0;
	} else if(x_axis > 0 && y_axis < 0){
		return 1;
	} else if(x_axis < 0 && y_axis > 0){
		return 2;
	} else if(x_axis < 0 && y_axis < 0){
		return 3;
	} else if(x_axis == 0 && y_axis > 0){
		return 4;
	} else if(x_axis == 0 && y_axis < 0){
		return 5;
	} else if(x_axis > 0 && y_axis == 0){
		return 6;
	} else if(x_axis < 0 && y_axis == 0){
		return 7;
	}
	/*
		4
		Y
		|
	2	|	0
  7 <- - - -X 6
	3	|	1
		|	
		5
	*/
	return 0;
}

//scaled to 32767 which is pi (180 degrees)
#define ATAN2A (2544>>4)
#define ATAN2B -(9418>>4)
#define ATAN2C (15065>>4)

//#define A 0.0776509570923569
//#define B -0.287434475393028
//#define C (M_PI_4 - A - B)

//https://stackoverflow.com/questions/42537957/fast-accurate-atan-arctan-approximation-algorithm
int Fast2ArcTan(int x)
{
	//(this has an opportunity to be sped up with DMAC as opposed to DMULS)
	int lx = x>>4;
	int xx = fxm(lx,lx);
	return (fxm((fxm((fxm(ATAN2A,xx) + ATAN2B),xx) + ATAN2C),lx))<<4;
}

//https://wirelesspi.com/3-ways-to-approximate-atan2-in-hardware/#mjx-eqn-equation-atan2
int fxAtan2(int x_axis, int y_axis)
{

	register volatile int result;
	if(x_axis == 0 && y_axis == 0) return 0;
	SetFixDiv(y_axis, x_axis);
	
	if(x_axis > 0){
		result = 0;
		result += (Fast2ArcTan(*DVDNTL));
	} else if(x_axis < 0 && y_axis >= 0){
		result = 32767; //(pi)
		result += (Fast2ArcTan(*DVDNTL)); 
	} else if(x_axis < 0 && y_axis < 0){
		result = -32767;
		result += (Fast2ArcTan(*DVDNTL));
	} else if(x_axis == 0 && y_axis > 0){
		result = 16384; //pi/2
	} else if(x_axis == 0 && y_axis < 0){
		result = -16384;
	}
	
	return result;
}

int	pt_plane_dist_scaled(int * ptreal, int * normal, int * offset)
{
	
	
	
	realNormal[X] = normal[X] + (offset[X]);
	realNormal[Y] = normal[Y] + (offset[Y]);
	realNormal[Z] = normal[Z] + (offset[Z]);
	
	pFNn[X] = (realNormal[X] - ptreal[X]);
	pFNn[Y] = (realNormal[Y] - ptreal[Y]);
	pFNn[Z] = (realNormal[Z] - ptreal[Z]);
	
	int pushrsamp = 0;
	int msb = 0;
	int shoffset = 0;
	
	int input = 0;
	input = JO_MAX(JO_ABS(pFNn[Y]),JO_ABS(pFNn[X]));
	input = JO_MAX(input, JO_ABS(pFNn[Z]));
	
	pushrsamp = input;
	
	while(pushrsamp & 0xFFFF0000)
	{
		pushrsamp >>=1;
		msb++;
	}

	shoffset = msb-1;
	
	pFNn[X] >>= shoffset;
	pFNn[Y] >>= shoffset;
	pFNn[Z] >>= shoffset;
	
	return fxdot(pFNn, normal);
}

int	ptalt_plane(int * ptreal, int * normal, int * offset) //Shifts down the pFNn to suppress overflows
{
	realNormal[X] = normal[X] + (offset[X]);
	realNormal[Y] = normal[Y] + (offset[Y]);
	realNormal[Z] = normal[Z] + (offset[Z]);
	pFNn[X] = (realNormal[X] - ptreal[X])>>8;
	pFNn[Y] = (realNormal[Y] - ptreal[Y])>>8;
	pFNn[Z] = (realNormal[Z] - ptreal[Z])>>8;
	return fxdot(pFNn, normal);
}

// Input 'ptreal' - a real-space / world-space point, tested against a plane
// Input 'normal' - Treated as both a point on the plane, and a vector normal to the plane
// Input 'offset' - The location of the plane (center, one point, that point)
// output - a dot product, where values approaching zero indicate closer and closer contact with the plane.
// Zero is perfect contact. You can do experiments to find out if you want less than or greater than zero to be "passed through".
// Typically, storing the value of this test for the previous frame is done, and if the values for the last frame and this frame differ,
// the plane is considered to have been passed (collided).
int	realpt_to_plane(int * ptreal, int * normal, int * offset)
{
	realNormal[X] = normal[X] + (offset[X]);
	realNormal[Y] = normal[Y] + (offset[Y]);
	realNormal[Z] = normal[Z] + (offset[Z]);
	pFNn[X] = realNormal[X] - ptreal[X];
	pFNn[Y] = realNormal[Y] - ptreal[Y];
	pFNn[Z] = realNormal[Z] - ptreal[Z];
	return fxdot(pFNn, normal);
}

//////////////////////////////////
// Line-to-plane projection function
// Line: p0->p1
// point_on_plane : a point on the plane
// unitNormal : the unit vector normal of the plane
// offset : world-space position of the point_on_plane. If point_on_plane is already, substitute with "zPt". (do not leave blank)
// output : the point at which the line intersects the plane
// return value : whether or not the output point is between p0 and p1
//////////////////////////////////
Bool	line_hit_plane_here(FIXED * p0, FIXED * p1, FIXED * point_on_plane, FIXED * unitNormal, FIXED * offset, int tolerance, FIXED * output)
{

	FIXED line_scalar = 0;
	FIXED vector_of_line[XYZ] = {0, 0, 0};
	FIXED vector_to_plane[XYZ] = {0, 0, 0};
	
	vector_of_line[X] = (p0[X] - p1[X]);
	vector_of_line[Y] = (p0[Y] - p1[Y]);
	vector_of_line[Z] = (p0[Z] - p1[Z]);

	vector_to_plane[X] = ((point_on_plane[X] + (offset[X])) - p0[X]);
	vector_to_plane[Y] = ((point_on_plane[Y] + (offset[Y])) - p0[Y]);
	vector_to_plane[Z] = ((point_on_plane[Z] + (offset[Z])) - p0[Z]);

	line_scalar = fxdiv(fxdot(vector_to_plane, unitNormal), fxdot(vector_of_line, unitNormal));
	if(line_scalar > (1000<<16) || line_scalar < -(1000<<16)){
		return false;
	}
	
	output[X] = (p0[X] + fxm(vector_of_line[X], line_scalar));
	output[Y] = (p0[Y] + fxm(vector_of_line[Y], line_scalar));
	output[Z] = (p0[Z] + fxm(vector_of_line[Z], line_scalar));

	return isPointonSegment(output, p0, p1, tolerance);
}


void	ray_to_plane(int * ray_normal, int * ray_pos, int * normal_of_plane, int * point_of_plane, int * hit)
{
	int vector_to_plane[3] = {point_of_plane[X] - ray_pos[X], point_of_plane[Y] - ray_pos[Y], point_of_plane[Z] - ray_pos[Z]};
	int line_scalar = fxdiv(fxdot(vector_to_plane, normal_of_plane), fxdot(ray_normal, normal_of_plane));
	//							Vector * Normal = No compensation?	Normal * Normal = Needs no compensation
	hit[X] = ray_pos[X] + fxm(ray_normal[X], line_scalar);
	hit[Y] = ray_pos[Y] + fxm(ray_normal[Y], line_scalar);
	hit[Z] = ray_pos[Z] + fxm(ray_normal[Z], line_scalar);
}

void * align_4(void * ptr)
{
	ptr = (void*)(((unsigned int)ptr) & 0xFFFFFFFC);
	ptr += 4;
	return ptr;
}

/*
from danny on the discord
looks to be a root-seeking algorithm
int32_t fast_fixed_point_sqrt(int32_t value)
{
    if (value <= 0)
        return 0;

    int32_t baseEstimation = 1 << 7;
    int32_t estimation = value >> 1;
    uint32_t iterationValue = estimation;
    do
    {
        estimation >>= 1;
        baseEstimation <<= 1;
    } while (iterationValue >>= 2);
    estimation <<= 8;

    return baseEstimation + estimation;
}
*/
