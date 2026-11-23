#include "format.h"
#include <stdbool.h>
#include <stdint.h>
#include <ctype.h>
#include <string.h>
#include "logger.h"
#include "sys/sys.h"
#include "common.h"
#include "phrases/phrases.h"
#include <inttypes.h>
#include "len.h"

static int parseFixedDigits(const char* str, size_t len, int* value) {
    if (!str || !value)
        return -1;

    int result = 0;

    for (size_t i = 0; i < len; i++) {
        if (!isDigit((unsigned char)str[i]))
            return -1;

        result = result * 10 + (str[i] - '0');
    }

    *value = result;
    return 0;
}

void timeFormat(const char* in, char* out) {
    char digits[6] = {0};
    int  dcount    = 0;

    // Extract digits (max 6)
    for (int i = 0; in[i] && dcount < 6; i++) {
        if (isDigit((unsigned char)in[i])) {
            digits[dcount++] = in[i];
        }
    }

    int pos = 0;
    int di  = 0;

    // HH
    for (int i = 0; i < 2; i++) {
        out[pos++] = (di < dcount) ? digits[di++] : '-';
    }

    out[pos++] = ':';

    // MM
    for (int i = 0; i < 2; i++) {
        out[pos++] = (di < dcount) ? digits[di++] : '-';
    }

    out[pos++] = ':';

    // SS
    for (int i = 0; i < 2; i++) {
        out[pos++] = (di < dcount) ? digits[di++] : '-';
    }

    out[pos] = '\0';
}

void dateFormat(const char* in, char* out) {
    char digits[8] = {0};
    int  dcount    = 0;

    // Extract digits (max 8)
    for (int i = 0; in[i] && dcount < 8; i++) {
        if (isDigit((unsigned char)in[i])) {
            digits[dcount++] = in[i];
        }
    }

    int pos = 0;
    int di  = 0;

    // YYYY
    for (int i = 0; i < 4; i++) {
        out[pos++] = (di < dcount) ? digits[di++] : '-';
    }

    out[pos++] = '/';

    // MM
    for (int i = 0; i < 2; i++) {
        out[pos++] = (di < dcount) ? digits[di++] : '-';
    }

    out[pos++] = '/';

    // DD
    for (int i = 0; i < 2; i++) {
        out[pos++] = (di < dcount) ? digits[di++] : '-';
    }

    out[pos] = '\0';
}

void getDateTimeUint(uint32_t* date, uint32_t* time) {
    DateTime* dt = OOP_CALL(sys(), getDateTime);
    Date_t    jd = getJalaliDate();
    int       hh, mm, ss;
    sscanf(dt->time, "%2d%2d%2d", &hh, &mm, &ss);
    *date = jd.year * 10000 + jd.month * 100 + jd.day;
    *time = hh * 10000 + mm * 100 + ss;
}

void dateTimeToStr(uint32_t date, uint32_t time, char* str, size_t size) {
    char dt[24] = {0};
    int  yy     = date / 10000;
    int  tmp    = (date % 10000);
    int  mm     = tmp / 100;
    int  dd     = tmp % 100;

    int hh  = time / 10000;
    tmp     = (time % 10000);
    int min = tmp / 100;
    int ss  = tmp % 100;
    snprintf(str, size, "%04d/%02d/%02d-%02d:%02d:%02d", yy, mm, dd, hh, min,
             ss);
}

void dateTimeToRawStr(uint32_t date, uint32_t time, char* str, size_t size) {
    char dt[24] = {0};
    int  yy     = date / 10000;
    int  tmp    = (date % 10000);
    int  mm     = tmp / 100;
    int  dd     = tmp % 100;

    int hh  = time / 10000;
    tmp     = (time % 10000);
    int min = tmp / 100;
    int ss  = tmp % 100;
    snprintf(str, size, "%04d%02d%02d%02d%02d%02d", yy, mm, dd, hh, min, ss);
}

void dateTimeToStrJal(uint32_t date, uint32_t time, char* str, size_t size) {
    int year  = (int)(date / 10000U);
    int month = (int)((date / 100U) % 100U);
    int day   = (int)(date % 100U);

    Date_t greg = {.year = year, .month = month, .day = day};

    Date_t jalali;
    gregorianToJalali(greg, &jalali);

    int hour   = (int)(time / 10000U);
    int minute = (int)((time / 100U) % 100U);
    int second = (int)(time % 100U);

    snprintf(str, size, "%04d/%02d/%02d-%02d:%02d:%02d", jalali.year,
             jalali.month, jalali.day, hour, minute, second);
}

void dateTimeToStrJalShort(uint32_t date, uint32_t time, char* str,
                           size_t size) {
    int year  = (int)(date / 10000U);
    int month = (int)((date / 100U) % 100U);
    int day   = (int)(date % 100U);

    Date_t greg = {.year = year, .month = month, .day = day};

    Date_t jalali;
    gregorianToJalali(greg, &jalali);

    int hour   = (int)(time / 10000U);
    int minute = (int)((time / 100U) % 100U);

    snprintf(str, size, "%02d/%02d-%02d:%02d", jalali.month, jalali.day, hour,
             minute);
}

void dateToStr(uint32_t date, char* str, size_t size) {
    int yy  = date / 10000;
    int tmp = (date % 10000);
    int mm  = tmp / 100;
    int dd  = tmp % 100;
    snprintf(str, size, "%04d/%02d/%02d", yy, mm, dd);
}

void dateToRawStr(uint32_t date, char* str, size_t size) {
    int yy  = date / 10000;
    int tmp = (date % 10000);
    int mm  = tmp / 100;
    int dd  = tmp % 100;
    snprintf(str, size, "%04d%02d%02d", yy, mm, dd);
}

void dateToJalaliStr(uint32_t date, char* out, size_t size) {
    int yy  = date / 10000;
    int tmp = (date % 10000);
    int mm  = tmp / 100;
    int dd  = tmp % 100;

    int    full_year = 2000 + yy; // adjust if needed
    Date_t greg;
    greg.day   = dd;
    greg.month = mm;
    greg.year  = full_year;
    Date_t jalali;
    gregorianToJalali(greg, &jalali);
    snprintf(out, size, "%02d/%02d/%02d", jalali.year % 100, jalali.month,
             jalali.day);
}

void timeToStr(uint32_t time, char* str, size_t size) {
    int hh  = time / 10000;
    int tmp = (time % 10000);
    int min = tmp / 100;
    int ss  = tmp % 100;
    snprintf(str, size, "%02d:%02d:%02d", hh, min, ss);
}

void timeToRawStr(uint32_t time, char* str, size_t size) {
    int hh  = time / 10000;
    int tmp = (time % 10000);
    int min = tmp / 100;
    int ss  = tmp % 100;
    snprintf(str, size, "%02d%02d%02d", hh, min, ss);
}

void shortDateTimeToStr(uint32_t date, uint32_t time, char* str, size_t size) {
    int tmp = (date % 10000);
    int mm  = tmp / 100;
    int dd  = tmp % 100;

    int hh  = time / 10000;
    int min = (time % 10000) / 100;

    snprintf(str, size, "%02d/%02d-%02d:%02d", mm, dd, hh, min);
}

void extractDatetimeStr(const char* buf, char* date, char* time) {
    // Basic length check (optional, for safety)
    if (strlen(buf) < 14) {
        // invalid input, you can handle error as needed
        date[0] = '\0';
        time[0] = '\0';
        return;
    }

    // Copy "yyyymmdd"
    memcpy(date, buf, 8);
    date[8] = '\0';

    // Copy "hhmmss"
    memcpy(time, buf + 8, 6);
    time[6] = '\0';
}

void extractDatetimeInt(const char* buf, uint32_t* date, uint32_t* time) {
    char tmp[9]; // enough for "yyyymmdd" + '\0'

    if (strlen(buf) < 14) {
        *date = -1;
        *time = -1;
        return;
    }

    // Extract date (yyyymmdd)
    memcpy(tmp, buf, 8);
    tmp[8] = '\0';
    *date  = toInt(tmp);

    // Extract time (hhmmss)
    memcpy(tmp, buf + 8, 6);
    tmp[6] = '\0';
    *time  = toInt(tmp);
}

void formatJalDateTimeStr(char* date, char* day, size_t out_size) {
    DateTime* dt = OOP_CALL(sys(), getDateTime);

    int yy, mm, dd;
    sscanf(dt->date, "%2d%2d%2d", &yy, &mm, &dd);

    int full_year = 2000 + yy; // adjust if needed
    snprintf(day, out_size, "%s", getDayName(full_year, mm, dd));
    Date_t greg;
    greg.day   = dd;
    greg.month = mm;
    greg.year  = full_year;
    Date_t jalali;
    gregorianToJalali(greg, &jalali);
    snprintf(date, out_size, "%04d/%02d/%02d", jalali.year, jalali.month,
             jalali.day);
}

static bool isValidGregorianDate(int y, int m, int d) {
    static const int daysInMonth[] = {31, 28, 31, 30, 31, 30,
                                      31, 31, 30, 31, 30, 31};

    if (y < 1601 || y > 2099 || m < 1 || m > 12)
        return false;

    int maxDay = daysInMonth[m - 1];

    bool leap = (y % 4 == 0) && (y % 100 != 0 || y % 400 == 0);

    if (m == 2 && leap)
        maxDay = 29;

    return d >= 1 && d <= maxDay;
}

void formatDateTimeStr(char* date, char* day, size_t out_size) {
    if (!date || !day || out_size == 0)
        return;

    date[0] = '\0';
    day[0]  = '\0';

    DateTime* dt = OOP_CALL(sys(), getDateTime);
    if (!dt)
        return;

    int    yy = 0, mm = 0, dd = 0;
    size_t len = strlen(dt->date);

    /* Assumes dt->date is a null-terminated string. */
    if (len != 6 && len != 8)
        return;

    for (size_t i = 0; i < len; ++i) {
        if (dt->date[i] < '0' || dt->date[i] > '9')
            return;
    }

    if (len == 8) {
        if (sscanf(dt->date, "%4d%2d%2d", &yy, &mm, &dd) != 3)
            return;
    } else {
        if (sscanf(dt->date, "%2d%2d%2d", &yy, &mm, &dd) != 3)
            return;
        yy += 2000;
    }

    if (!isValidGregorianDate(yy, mm, dd))
        return;

    Date_t greg = {.year = yy, .month = mm, .day = dd};

    Date_t jalali;
    gregorianToJalali(greg, &jalali);

    const char* dayName = getDayName(yy, mm, dd);

    if (dayName)
        snprintf(day, out_size, "%s", dayName);

    snprintf(date, out_size, "%02d/%02d/%02d", jalali.year % 100, jalali.month,
             jalali.day);
}

void formatTimeStr(char* out, size_t out_size) {
    DateTime* dt = OOP_CALL(sys(), getDateTime);

    int hh, mm;
    sscanf(dt->time, "%2d%2d", &hh, &mm);

    snprintf(out, out_size, "%02d:%02d", hh, mm);
}

int amountSeparator(const char* in, char* out, size_t out_size) {
    size_t len;
    size_t commas;
    size_t out_len;
    size_t i, j;

    if (!in || !out)
        return -1;

    len = strlen(in);

    /* empty string → empty output */
    if (len == 0) {
        if (out_size > 0)
            out[0] = '\0';
        return 0;
    }

    /* validate digits only */
    for (i = 0; i < len; i++) {
        if (!isDigit((char)in[i])) {
            return -1;
        }
    }

    commas  = (len - 1) / 3;
    out_len = len + commas;
    if (out_size < out_len + 1)
        return -1;

    out[out_len] = '\0';

    /* build output from right to left */
    i         = len;
    j         = out_len;
    int count = 0;

    while (i > 0) {
        out[--j] = in[--i];
        count++;

        if (count == 3 && i > 0) {
            out[--j] = ',';
            count    = 0;
        }
    }

    return 0;
}

int timeSeparator(const char* in, char* out, size_t out_size) {
    if (!in || !out)
        return -1;

    if (strlen(in) != 6)
        return -1;

    for (int i = 0; i < 6; i++) {
        if (!isDigit((unsigned char)in[i]))
            return -1;
    }

    /* "HH:MM:SS" => 8 chars + null */
    if (out_size < 9)
        return -1;

    out[0] = in[0];
    out[1] = in[1];
    out[2] = ':';
    out[3] = in[2];
    out[4] = in[3];
    out[5] = ':';
    out[6] = in[4];
    out[7] = in[5];
    out[8] = '\0';

    return 0;
}

int dateSeparator(const char* in, char* out, size_t out_size) {
    size_t len;

    if (!in || !out)
        return -1;

    len = strlen(in);

    /* Accept only 6 or 8 digits */
    if (!(len == 6 || len == 8))
        return -1;

    for (size_t i = 0; i < len; i++) {
        if (!isDigit((unsigned char)in[i]))
            return -1;
    }

    /* Output size: len + 2 separators + null */
    if (out_size < len + 3)
        return -1;

    if (len == 6) {
        /* YY/MM/DD */
        out[0] = in[0];
        out[1] = in[1];
        out[2] = '/';
        out[3] = in[2];
        out[4] = in[3];
        out[5] = '/';
        out[6] = in[4];
        out[7] = in[5];
        out[8] = '\0';
    } else {
        /* YYYY/MM/DD */
        out[0]  = in[0];
        out[1]  = in[1];
        out[2]  = in[2];
        out[3]  = in[3];
        out[4]  = '/';
        out[5]  = in[4];
        out[6]  = in[5];
        out[7]  = '/';
        out[8]  = in[6];
        out[9]  = in[7];
        out[10] = '\0';
    }

    return 0;
}

void gregorianToJalali(Date_t greg, Date_t* jalali) {
    int array[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};

    if (greg.year <= 1600) {
        greg.year -= 621;
        jalali->year = 0;
    } else {
        greg.year -= 1600;
        jalali->year = 979;
    }

    int temp = (greg.month > 2) ? (greg.year + 1) : greg.year;
    int days = ((int)((temp + 3) / 4)) + (365 * greg.year) -
               ((int)((temp + 99) / 100)) - 80 + array[greg.month - 1] +
               ((int)((temp + 399) / 400)) + greg.day;
    jalali->year += 33 * ((int)(days / 12053));
    days %= 12053;
    jalali->year += 4 * ((int)(days / 1461));
    days %= 1461;

    if (days > 365) {
        jalali->year += (int)((days - 1) / 365);
        days = (days - 1) % 365;
    }

    jalali->month =
        (days < 186) ? 1 + (int)(days / 31) : 7 + (int)((days - 186) / 30);

    jalali->day = 1 + ((days < 186) ? (days % 31) : ((days - 186) % 30));
}

int gregorianToJalaliStr(const char* in_date, char* out_date) {
    int gy, gm, gd;
    int jy, jm, jd;

    if (!in_date || !out_date)
        return -1;

    /* must be exactly 6 digits */
    if (strlen(in_date) != 6)
        return -1;

    for (int i = 0; i < 6; i++) {
        if (!isDigit((unsigned char)in_date[i]))
            return -1;
    }

    /* parse YYMMDD safely */
    gy = (in_date[0] - '0') * 10 + (in_date[1] - '0');
    gy += 2000;

    gm = (in_date[2] - '0') * 10 + (in_date[3] - '0');
    gd = (in_date[4] - '0') * 10 + (in_date[5] - '0');

    /* basic range check */
    if (gm < 1 || gm > 12 || gd < 1 || gd > 31)
        return -1;

    /* assume this function already exists */
    Date_t greg;
    greg.day   = gd;
    greg.month = gm;
    greg.year  = gy;
    Date_t jalali;
    gregorianToJalali(greg, &jalali);

    /* format as YYMMDD */
    sprintf(out_date, "%02d%02d%02d", jalali.year % 100, jalali.month,
            jalali.day);

    return 0;
}

Date_t getJalaliDate() {
    DateTime* dt = OOP_CALL(sys(), getDateTime);

    int yy, mm, dd;
    sscanf(dt->date, "%2d%2d%2d", &yy, &mm, &dd);

    int    full_year = 2000 + yy; // adjust if needed
    Date_t greg;
    greg.day   = dd;
    greg.month = mm;
    greg.year  = full_year;
    Date_t jalali;
    gregorianToJalali(greg, &jalali);
    return jalali;
}

static void jalaliToGregorianUnchecked(Date_t jalali, Date_t* gregorian) {
    int jy = jalali.year;
    int jm = jalali.month;
    int jd = jalali.day;

    jy += 1595;

    int days =
        -355668 + (365 * jy) + ((jy / 33) * 8) + (((jy % 33) + 3) / 4) + jd;

    if (jm < 7)
        days += (jm - 1) * 31;
    else
        days += ((jm - 7) * 30) + 186;

    int gy = 400 * (days / 146097);
    days %= 146097;

    if (days > 36524) {
        days--;

        gy += 100 * (days / 36524);
        days %= 36524;

        if (days >= 365)
            days++;
    }

    gy += 4 * (days / 1461);
    days %= 1461;

    if (days > 365) {
        gy += (days - 1) / 365;
        days = (days - 1) % 365;
    }

    int gd = days + 1;

    bool leap = ((gy % 4 == 0) && (gy % 100 != 0)) || (gy % 400 == 0);

    int monthDays[] = {0,  31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31,
                       30, 31};

    int gm;

    for (gm = 1; gm <= 12; gm++) {
        if (gd <= monthDays[gm])
            break;

        gd -= monthDays[gm];
    }

    gregorian->year  = gy;
    gregorian->month = gm;
    gregorian->day   = gd;
}

bool isValidJalaliDate(Date_t date) {
    if (date.year <= 0)
        return false;

    if (date.month < 1 || date.month > 12)
        return false;

    if (date.day < 1)
        return false;

    if (date.month <= 6) {
        if (date.day > 31)
            return false;
    } else if (date.month <= 11) {
        if (date.day > 30)
            return false;
    } else {
        /*
         * Esfand can have 29 or 30 days.
         * Reject > 30 here, then determine whether day 30
         * actually exists using a round-trip conversion.
         */
        if (date.day > 30)
            return false;
    }

    /*
     * Dates except Esfand 30 are already fully validated.
     */
    if (!(date.month == 12 && date.day == 30))
        return true;

    Date_t greg;
    Date_t check;

    jalaliToGregorianUnchecked(date, &greg);
    gregorianToJalali(greg, &check);

    return check.year == date.year && check.month == date.month &&
           check.day == date.day;
}

int jalaliToGregorian(Date_t jalali, Date_t* gregorian) {
    if (!gregorian)
        return -1;

    if (!isValidJalaliDate(jalali))
        return -1;

    jalaliToGregorianUnchecked(jalali, gregorian);

    return 0;
}

int jalaliDateStrToGregorianUint(const char* in, uint32_t* out) {
    if (!in || !out)
        return -1;

    /*
     * Financial/report input should be unambiguous:
     *
     * YYYYMMDD
     */
    if (strlen(in) != 8)
        return -1;

    Date_t jalali;

    if (parseFixedDigits(in, 4, &jalali.year) != 0 ||
        parseFixedDigits(in + 4, 2, &jalali.month) != 0 ||
        parseFixedDigits(in + 6, 2, &jalali.day) != 0) {

        return -1;
    }

    if (!isValidJalaliDate(jalali))
        return -1;

    Date_t gregorian;

    if (jalaliToGregorian(jalali, &gregorian) != 0)
        return -1;

    *out = ((uint32_t)gregorian.year * 10000U) +
           ((uint32_t)gregorian.month * 100U) + (uint32_t)gregorian.day;

    return 0;
}

int compareDateTimeUint(uint32_t date1, uint32_t time1, uint32_t date2,
                        uint32_t time2) {
    if (date1 < date2)
        return -1;

    if (date1 > date2)
        return 1;

    if (time1 < time2)
        return -1;

    if (time1 > time2)
        return 1;

    return 0;
}

int timeStrToUint(const char* in, uint32_t* out) {
    if (!in || !out)
        return -1;

    size_t len = strlen(in);

    if (len != 4 && len != 6)
        return -1;

    int hh;
    int mm;
    int ss = 0;

    if (parseFixedDigits(in, 2, &hh) != 0 ||
        parseFixedDigits(in + 2, 2, &mm) != 0) {
        return -1;
    }

    if (len == 6) {
        if (parseFixedDigits(in + 4, 2, &ss) != 0)
            return -1;
    }

    if (hh < 0 || hh > 23)
        return -1;

    if (mm < 0 || mm > 59)
        return -1;

    if (ss < 0 || ss > 59)
        return -1;

    *out = ((uint32_t)hh * 10000U) + ((uint32_t)mm * 100U) + (uint32_t)ss;

    return 0;
}